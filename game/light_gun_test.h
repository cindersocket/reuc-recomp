#pragma once
#include "gun_settings.h"
#include "light_gun_input.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
namespace uc {
inline std::string gun_calibration_json(const LightGunInput::Calibration& c) {
    return "{\"stage\":"+std::to_string(unsigned(c.view.stage))+",\"player\":"+std::to_string(c.view.player)+",\"target\":"+std::to_string(c.view.target)
        +",\"results\":["+std::to_string(unsigned(c.view.results[0]))+","+std::to_string(unsigned(c.view.results[1]))+"],\"offered\":"+(c.offered ? "true" : "false")+"}";
}
// The test harness's light guns: what `gun` commands bring goes through the reader, the mode switch and the parser like a real gun's reports.
class TestGuns {
public:
    void report(unsigned player,const std::string& bytes) {
        std::lock_guard lock(mutex_);
        if(!plugged_.at(player)) {
            plugged_[player]=true;
            GunEvent in; in.kind=GunEvent::Kind::arrived; in.id=player+1; in.vendor=kGunVendor; in.product=uint16_t(kGunFirstProduct+player); pending_.push_back(in);
        }
        if(const bool pulled=bytes.size()>5 && bytes[0]==3 && bytes[5]&1; pulled!=pulled_[player]) { pulled_[player]=pulled; if(pulled) std::fprintf(stderr,"[lightgun] test gun %u trigger at %.1f ms\n",player+1,ms()); }   // to see how soon the kick follows
        GunEvent e; e.id=player+1; e.report.assign(bytes.begin(),bytes.end()); pending_.push_back(std::move(e));
    }
    std::unique_ptr<GunTransport> open() {
        struct Transport final : GunTransport {
            TestGuns& guns; explicit Transport(TestGuns& g) : guns(g) {}
            void poll(std::vector<GunEvent>& out,unsigned) override {
                { std::lock_guard lock(guns.mutex_); out.insert(out.end(),guns.pending_.begin(),guns.pending_.end()); guns.pending_.clear(); }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            bool command(uint64_t id,std::string_view text) override { std::fprintf(stderr,"[lightgun] test gun %u got %.*s at %.1f ms\n",unsigned(id),int(text.size()),text.data(),ms()); return true; }
            bool calibrate(uint64_t id,const std::vector<GunRead>& reads) override {
                unsigned value=0xFF; for(const auto read:reads) value=read==GunRead::set ? value|1 : (value<<1)&0xFF;
                if(value==kGunSaveByte) {   // it starts anew: gone until its next report
                    std::lock_guard lock(guns.mutex_); guns.plugged_.at(id-1)=false; GunEvent out; out.kind=GunEvent::Kind::left; out.id=id; guns.pending_.push_back(out);
                }
                std::fprintf(stderr,"[lightgun] test gun %u calibration register %02X\n",unsigned(id),value);
                std::this_thread::sleep_for(std::chrono::milliseconds(10)*reads.size()); return true;
            }
        };
        return std::make_unique<Transport>(*this);
    }
private:
    static double ms() { return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    std::array<bool,kGunPlayers> pulled_{};
    std::mutex mutex_;
    std::vector<GunEvent> pending_;
    std::array<bool,kGunPlayers> plugged_{};
};
}
