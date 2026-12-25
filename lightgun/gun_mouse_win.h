#pragma once
#include "light_gun.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>
namespace lightgun {
// The gun's product number in a Windows device id or path ("...VID_0483&PID_5750..."), whatever its case.
inline std::optional<uint16_t> gun_product_of(std::wstring_view text) {
    constexpr std::wstring_view kIs=L"VID_0483&PID_575";
    const auto upper=[](wchar_t c) { return c>=L'a' && c<=L'z' ? wchar_t(c-L'a'+L'A') : c; };
    const auto at=std::search(text.begin(),text.end(),kIs.begin(),kIs.end(),[&](wchar_t a,wchar_t b) { return upper(a)==b; });
    if(text.end()-at<=std::ptrdiff_t(kIs.size())) return std::nullopt;
    const int digit=int(at[std::ptrdiff_t(kIs.size())])-L'0';
    return digit>=0 && digit<int(kGunProducts) ? std::optional(uint16_t(kGunFirstProduct+digit)) : std::nullopt;
}
// Windows keeps a gun's mouse reports to itself: only Raw Input shows them, and a program has one registration for that (raw_input_backend.cpp). It hands the guns' part over here,
// the guns' transport takes it. The game listens only while a gun may be a mouse, just found or being calibrated: SDL cannot read the first player's mouse meanwhile.
class GunMouse {
public:
    static GunMouse& instance() { static GunMouse mouse; return mouse; }
    void claim(uint16_t product,bool on) { std::lock_guard lock(mutex_); if(auto* gun=find(product)) *gun=Gun{.claimed=on}; }   // the transport has this gun: its mouse is no player's
    void listen(uint16_t product,std::chrono::seconds time) { std::lock_guard lock(mutex_); if(auto* gun=find(product)) gun->until=Clock::now()+time; }
    bool wanted() const { std::lock_guard lock(mutex_); for(const auto& gun:guns_) if(gun.claimed && gun.until>Clock::now()) return true; return false; }
    // From the Raw Input side. x and y as Windows gives them (0..65535); false: nobody has this gun, it stays a mouse.
    bool feed(uint16_t product,bool moved,long x,long y,uint8_t pressed,uint8_t released) {
        std::lock_guard lock(mutex_);
        auto* gun=find(product);
        if(!gun || !gun->claimed) return false;
        gun->buttons=uint8_t((gun->buttons|pressed)&~released);
        if(moved) { gun->x=scale(x,1023); gun->y=scale(y,767); }
        if(reports_.size()<4096) reports_.push_back({product,{1,gun->buttons,uint8_t(gun->x),uint8_t(gun->x>>8),uint8_t(gun->y),uint8_t(gun->y>>8)}});
        return true;
    }
    struct Report { uint16_t product; std::array<uint8_t,6> bytes; };   // as the gun sends report 1
    std::vector<Report> take() { std::lock_guard lock(mutex_); return std::exchange(reports_,{}); }
private:
    using Clock=std::chrono::steady_clock;
    struct Gun { bool claimed=false; Clock::time_point until{}; uint8_t buttons=0; uint16_t x=0,y=0; };
    static uint16_t scale(long value,long most) { return uint16_t((std::clamp(value,0l,65535l)*most+32767)/65535); }
    Gun* find(uint16_t product) { const auto n=gun_player(kGunVendor,product); return n ? &guns_[*n] : nullptr; }
    mutable std::mutex mutex_;
    std::array<Gun,kGunProducts> guns_{};
    std::vector<Report> reports_;
};
}
