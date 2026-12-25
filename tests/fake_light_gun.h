#pragma once
#include "check.h"
#include "light_gun_transport.h"
#include "gun_settings.h"
#include "light_gun_rack.h"
#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
// Simulated RS3 guns for the tests, one USB bus per FakeUsb.
namespace uc {
inline std::vector<uint8_t> controller(unsigned x,unsigned y,unsigned buttons,unsigned hat=0) { return {3,uint8_t(x),uint8_t(x>>8),uint8_t(y),uint8_t(y>>8),uint8_t(buttons),0,uint8_t(hat)}; }
// The gun's own side of a calibration, as the maker's program treats it: a register that name-string reads fill, four shots in order, then the save.
struct Calibrating {
    unsigned reg=0x5A,shots=0,saves=0,cancels=0; bool open=false;   // cancels: those with nothing to cancel
    void read(GunRead what) { reg=what==GunRead::set ? reg|1 : (reg<<1)&0xFF; }
    void take(const std::vector<GunRead>& reads,bool mouse,size_t only=~size_t(0)) {   // only: the reads that arrive before the contact is lost
        for(size_t i=0;i<std::min(only,reads.size());++i) read(reads[i]);
        if(only<reads.size() || reads==gun_register_clear()) return;
        CHECK(mouse);
        if(reg==kGunCancelByte) { cancels+=!open; open=false; shots=0; return; }
        if(reg==kGunSaveByte) { CHECK(shots==4); open=false; shots=0; ++saves; return; }
        CHECK(shots<4 && reg==kGunShotByte[shots]); open=true; ++shots;
    }
};
// Guns that behave as measured: a mode command changes the reports and is followed by blank ones; the numbers are the players'; both have one serial number, so only the id differs.
struct FakeGun { uint16_t product; bool mouse,deaf,own_reload=true; Calibrating calibrating{}; int port_after=0; bool driven=false; };   // port_after: so many commands find no serial port
struct FakeUsb {
    std::mutex mutex; std::map<uint64_t,FakeGun> guns; std::vector<GunEvent> pending; std::vector<GunCommand> sent; uint64_t last=0; bool open=false;
    uint64_t plug(uint16_t product,bool mouse,bool deaf=false,bool readable=true) {
        std::lock_guard lock(mutex); guns[++last]={product,mouse,deaf};
        GunEvent e; e.kind=GunEvent::Kind::arrived; e.id=last; e.vendor=kGunVendor; e.product=product; e.readable=readable; pending.push_back(e); return last;
    }
    void unplug(uint64_t id) { std::lock_guard lock(mutex); guns.erase(id); GunEvent e; e.kind=GunEvent::Kind::left; e.id=id; pending.push_back(e); }
    void use(uint64_t id,unsigned x,unsigned y,unsigned buttons,unsigned hat=0) {
        std::lock_guard lock(mutex); GunEvent e; e.id=id;
        e.report=guns.at(id).mouse ? std::vector<uint8_t>{1,uint8_t(buttons&1),uint8_t(x|1),0,uint8_t(y),0} : controller(x,y,buttons,hat); pending.push_back(e);
    }
};
struct FakeTransport final : GunTransport {
    FakeUsb& usb; explicit FakeTransport(FakeUsb& u) : usb(u) { std::lock_guard lock(usb.mutex); usb.open=true; }
    ~FakeTransport() override { std::lock_guard lock(usb.mutex); usb.open=false; }
    void poll(std::vector<GunEvent>& out,unsigned) override {
        { std::lock_guard lock(usb.mutex); out.insert(out.end(),usb.pending.begin(),usb.pending.end()); usb.pending.clear(); }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    bool calibrate(uint64_t id,const std::vector<GunRead>& reads) override {
        std::lock_guard lock(usb.mutex); const auto at=usb.guns.find(id); if(at==usb.guns.end()) return false;
        at->second.calibrating.take(reads,at->second.mouse); return true;
    }
    bool command(uint64_t id,std::string_view text) override {
        std::lock_guard lock(usb.mutex); usb.sent.push_back({id,std::string(text)});
        const auto at=usb.guns.find(id); if(at==usb.guns.end()) return false;
        auto& gun=at->second; GunEvent e; e.id=id;
        if(gun.port_after>0) { --gun.port_after; return false; }
        if(text=="ZS" || text=="ZX") gun.driven=text=="ZS";
        if(text=="ZA" || text=="ZB") { gun.own_reload=text=="ZA"; return true; }
        if(text!="ZM" && text!="ZJ") return true;
        if(!gun.deaf) gun.mouse=text=="ZM";
        e.report=std::vector<uint8_t>(gun.mouse ? 8 : 6,0); e.report[0]=gun.mouse ? 3 : 1; usb.pending.push_back(e);
        return true;
    }
};
// Runs `done` again and again, for some seconds at most.
template<class F> bool until(F&& done) { for(int i=0;i<3000;++i) { if(done()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(2)); } return false; }
}
