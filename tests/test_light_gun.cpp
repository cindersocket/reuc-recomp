// The light guns against simple models of what they must do, on random input: the reports, the magazine, the players, the mode switch, the monitor choice, the config object.
#include "check.h"
#include "display_choice.h"
#include "light_gun_config.h"
#include "gun_mouse_win.h"
#include "light_gun_input.h"
#ifndef _WIN32
#include "light_gun_sysfs.h"
#endif
#include "native_input.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <utility>
using namespace uc;
namespace {
constexpr uint64_t ms=1000000;
std::vector<uint8_t> controller(unsigned x,unsigned y,unsigned buttons,unsigned hat=0) { return {3,uint8_t(x),uint8_t(x>>8),uint8_t(y),uint8_t(y>>8),uint8_t(buttons),0,uint8_t(hat)}; }
// Presses reach the game as GunState decides. The model keeps only what a player would say: is the magazine in, and what does the game believe is held.
void magazine(unsigned seed) {
    std::mt19937 r(seed);
    GunState gun; GunSettings s; std::vector<GunOutput> out;
    s.bottom_only=r()%2; s.edge_size=1+r()%20; s.recoil=r()%2;
    GunPlay play{true,GunOffscreen(r()%3),GunReload(r()%2)};
    unsigned raw=0; bool out_of_gun=false; uint64_t now=ms,last_blow=0; std::set<unsigned> held; int reloads=0;
    for(int step=0;step<3000;++step) {
        now+=(r()%8 ? 1+r()%60 : 700+r()%900)*ms;
        if(r()%97==0) play.gameplay=!play.gameplay;
        const bool in_play=play.gameplay;
        const unsigned before=raw;
        if(r()%3==0) raw^=1u<<(r()%6);
        const unsigned x=r()%1024,y=r()%5 ? r()%1024 : 1022;
        const auto report=parse_gun_report(controller(x,y,raw,r()%9)); CHECK(report);
        const unsigned pressed=raw&~before;
        if(r()%50==0) { play.fire=1u<<(r()%2 ? 0 : 2); play.weapon=1u<<(r()%2 ? 4 : 5); }   // assigned anew
        const bool off=(x==0 && y==0) || gun_off_screen(std::min(1.f,x/1023.f),std::min(1.f,y/1023.f),s);
        bool blow=pressed&8; if(blow && last_blow && now-last_blow<600*ms) blow=false; if(blow) last_blow=now;
        if(!in_play || play.reload!=GunReload::magazine) out_of_gun=false;
        int expected=0; bool shot=pressed&play.fire;
        if(in_play) {
            if(play.offscreen==GunOffscreen::aim && off && (blow || (pressed&2))) { expected=1; out_of_gun=false; }
            else {
                if((pressed&2) && play.reload==GunReload::magazine) out_of_gun=true;
                if(blow && (out_of_gun || play.reload==GunReload::button)) { expected=1; out_of_gun=false; }
            }
            if(pressed&play.weapon) out_of_gun=false;
            if(shot && off && play.offscreen==GunOffscreen::shoot) { ++expected; out_of_gun=false; shot=false; }
        }
        out.clear(); gun.feed(*report,now,play,s,out);
        int seen=0; bool fired=false;
        for(const auto& o:out) {
            if(o.kind==GunOutput::Kind::reload) ++seen;
            if(o.kind==GunOutput::Kind::button) {
                CHECK(held.contains(unsigned(o.button))!=o.down);          // never twice the same way
                if(o.down) held.insert(unsigned(o.button)); else held.erase(unsigned(o.button));
                if((play.fire&(1u<<unsigned(o.button))) && o.down) fired=true;
            }
            if(o.kind==GunOutput::Kind::aim) CHECK(o.x>=0 && o.x<=1 && o.y>=0 && o.y<=1);
        }
        CHECK(seen==expected); CHECK(fired==shot); CHECK(gun.magazine_out()==out_of_gun);
        for(const unsigned b:held) CHECK(raw&(1u<<b));                     // nothing stays held that the player let go
        reloads+=seen;
    }
    out.clear(); gun.reset(out);
    for(const auto& o:out) if(o.kind==GunOutput::Kind::button) { CHECK(!o.down); held.erase(unsigned(o.button)); }
    CHECK(held.empty()); CHECK(reloads>0);
}
void parser() {
    std::mt19937 r(7);
    for(int i=0;i<200000;++i) {   // anything a device may send
        std::vector<uint8_t> bytes(r()%12); for(auto& b:bytes) b=uint8_t(r()); if(!bytes.empty() && r()%2) bytes[0]=uint8_t(r()%5);
        const auto report=parse_gun_report(bytes);
        if(!report) continue;
        CHECK(report->x>=0 && report->x<=1 && report->y>=0 && report->y<=1 && report->buttons<64);
        CHECK(std::abs(report->stick[0])<=1 && std::abs(report->stick[1])<=1);
        CHECK(report->mode==(bytes[0]==3 ? GunMode::controller : GunMode::mouse));
    }
}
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
template<class F> bool until(F&& done) { for(int i=0;i<3000;++i) { if(done()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(2)); } return false; }
// Slide and lights against a simple gun, on random play: shots, reloads, other weapons, the game letting go and taking over again.
void ammo() {
    std::mt19937 r(5);
    for(int round=0;round<300;++round) {
        GunRack rack; rack.arrive(1,0x0483,0x5750,true,0);
        GunOrders o; o.drive=true;
        uint64_t now=kGunListen,last=0,emptied=0; bool cleared=false,driven=false,slide=false; unsigned lights=0,kicks=0,shots=0,locks=0,empties=0; std::vector<std::pair<uint64_t,uint64_t>> held;
        const auto held_in_30s=[&](uint64_t end) { uint64_t sum=0; for(const auto& [from,to]:held) { const uint64_t a=std::max(from,end>30000000000ull ? end-30000000000ull : 0),b=std::min(to ? to : end,end); if(b>a) sum+=b-a; } return sum; };
        const auto run=[&](uint64_t ms) {
            for(uint64_t end=now+ms*1000000;now<end;now+=5000000) for(const auto& c:rack.tick(now,o)) {
                CHECK(!last || now-last>=83000000); last=now;
                if(c.text=="ZS") CHECK(cleared);
                if(c.text=="ZX") cleared=true;
                if(c.text=="ZS" || c.text=="ZX") { CHECK(!slide); driven=c.text=="ZS"; lights=0; }
                else if(c.text[1]>='0' && c.text[1]<='6') {
                    CHECK(driven);
                    if(c.text=="Z0") { CHECK(!slide); slide=true; lights=0; ++locks; held.push_back({now,0}); }
                    else if(c.text=="Z6") { if(slide) held.back().second=now; slide=false; lights=5; CHECK(held_in_30s(now)<=9600000000ull); }
                    else { CHECK(!slide); lights=unsigned(c.text[1]-'0'); ++kicks; }
                }
            }
        };
        GunAmmo& a=o.ammo[0]; a={true,false,1,0,1+r()%60}; a.left=a.capacity; run(1000);
        CHECK(driven && lights==5 && !slide && !kicks);
        for(int step=0;step<40;++step) {
            const auto was=a.left; bool changed=false;
            if(r()%12==0) {   // quiet: the slide lies still from the first moment, whoever drove it before
                o.recoil=false; o.drive=r()%2; run(400); CHECK(driven && !slide);
                const auto silent=kicks+locks;
                for(int i=0;i<20;++i) { a.left=r()%(a.capacity+1); a.weapon+=r()%3==0; run(r()%400); }
                CHECK(driven && !slide && kicks+locks==silent);
                o.recoil=o.drive=true; changed=true; if(!a.left) ++empties;
            }
            switch(r()%6) {
            case 0: a.reloading=true; run(r()%900); a.reloading=false; a.left=a.capacity; break;
            case 1: a.weapon+=1; a.capacity=1+r()%60; a.left=r()%(a.capacity+1); changed=true; break;
            case 2: if(r()%4==0) { o.drive=false; run(500); CHECK(!driven && !slide); o.drive=true; changed=true; } break;
            default: if(a.left) { --a.left; ++shots; }
            }
            if(changed) ++shots;                                                         // another weapon may show itself with one kick
            if(!a.left && (was || changed)) { ++empties; emptied=now; }
            if(r()%30==0) { rack.leave(1); if(slide) held.back().second=now; slide=driven=cleared=false; lights=0; run(50); rack.arrive(1,0x0483,0x5750,true,now); run(1200); ++empties; ++shots; }
            run(r()%8==0 ? 4000+r()%9000 : r()%3 ? 450 : 20+r()%200);
            if(r()%3==0) {
                run(450);
                CHECK(!slide || !a.left); if(!a.left && !slide) CHECK(std::any_of(held.begin(),held.end(),[&](const auto& h) { return h.second+30000000000ull>emptied; }));   // closed on an empty weapon only after a lock: during this emptiness, or so shortly before that the magnet was warm
                CHECK(held_in_30s(now)<=9600000000ull);
                if(a.left && !(lights==5 && locks)) CHECK(lights==std::clamp((a.left*5+a.capacity-1)/a.capacity,1u,5u));
            }
        }
        run(450); CHECK(kicks<=shots && locks<=empties);
        bool open=slide;                                                                  // the end: nothing stays locked or driven
        std::string end; for(const auto& c:rack.closing()) { end+=c.text; if(c.text=="Z6") open=false; }
        CHECK(!open && end.ends_with("ZX"));
    }
}
void devices() {
    FakeUsb usb; NativeInput first,second;
    for(auto* i:{&first,&second}) { i->extent(1280,720); i->focus(true); i->context(InputContext::gameplay); }
    GunSettings settings; settings.offscreen={GunOffscreen::aim,GunOffscreen::off};
    const GunScreen screen{0,0,1920,1080,320,180,1280,720,1280,720};
    uint64_t one=0,two=0;
    {
        LightGunInput guns([&] { return std::make_unique<FakeTransport>(usb); });
        bool joined=false;
        const auto step=[&](bool active=true) { guns.update({LightGunInput::Player{&first,true},joined ? LightGunInput::Player{&second,true} : LightGunInput::Player{}},active,screen,settings,
                                                            [&] { joined=true; return LightGunInput::Player{&second,true}; }); };
        const auto ready=[&](unsigned n) { step(); std::lock_guard lock(usb.mutex); const auto& g=usb.guns.at(n ? two : one); return !g.mouse && g.own_reload==(settings.offscreen[n]==GunOffscreen::aim); };
        one=usb.plug(0x5750,true); two=usb.plug(0x5751,false);
        usb.use(one,3,3,0);                                                              // it says it is a mouse before the first command
        CHECK(until([&] { return ready(0) && ready(1); }));                              // switched by the game, each with its own ZA / ZB
        settings.offscreen={GunOffscreen::shoot,GunOffscreen::aim};
        CHECK(until([&] { return ready(0) && ready(1); }));                              // a changed setting reaches the guns
        settings.offscreen={GunOffscreen::off,GunOffscreen::off};
        CHECK(until([&] { return ready(0) && ready(1); }));
        // Each gun plays for its own player, and gun 2 only once its front button joined.
        usb.use(two,512,512,1); usb.use(two,512,512,0); usb.use(one,512,512,0);
        CHECK(until([&] { step(); return first.latest_aim()[0]!=0 || first.latest_aim()[1]!=0 || guns.status().players[0].mode==GunMode::controller; }));
        CHECK(!joined);
        const auto fired=[](NativeInput& i) { const auto f=i.consume_actions(); return (f.pressed&(uint64_t(1)<<unsigned(Action::fire)))!=0; };
        const auto reloaded=[](NativeInput& i) { const auto f=i.consume_actions(); return (f.pressed&(uint64_t(1)<<unsigned(Action::reload)))!=0; };
        fired(first); fired(second);
        usb.use(two,512,512,4); CHECK(until([&] { step(); return joined; })); usb.use(two,512,512,0); step(); fired(second);
        usb.use(two,512,512,1); CHECK(until([&] { step(); return fired(second); })); CHECK(!fired(first)); usb.use(two,512,512,0);
        usb.use(one,512,512,1); CHECK(until([&] { step(); return fired(first); })); usb.use(one,512,512,0);
        // Without the magazine there is no shot; the strike brings it back and reloads once.
        usb.use(one,512,512,2); usb.use(one,512,512,0); usb.use(one,512,512,1); usb.use(one,512,512,0);
        for(int i=0;i<30;++i) { step(); CHECK(!fired(first)); std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
        usb.use(one,512,512,8); CHECK(until([&] { step(); return reloaded(first); })); usb.use(one,512,512,0);
        CHECK(until([&] { usb.use(one,512,512,1); usb.use(one,512,512,0); step(); return fired(first); }));
        // A menu lets go of everything, and unplugging does too.
        usb.use(one,512,512,1); CHECK(until([&] { step(); return first.consume_actions().held!=0; }));
        step(false); CHECK(first.consume_actions().held==0);
        usb.use(one,512,512,0); usb.use(one,512,512,1,3); CHECK(until([&] { step(); return first.consume_actions().held!=0; }));
        usb.unplug(one); CHECK(until([&] { step(); return !guns.status().players[0].present; })); const auto gone=first.consume_actions(); CHECK(gone.held==0 && gone.camera[0]==0);
        // Numbers this game has no player for, two guns with one number, a gun the system refuses, a gun that will not switch.
        const auto third=usb.plug(0x5752,false),twin=usb.plug(0x5751,false),locked=usb.plug(0x5750,true,false,false);
        CHECK(until([&] { step(); const auto s=guns.status(); return s.bad_number && s.same_number && s.players[0].problem==GunProblem::no_access; }));
        usb.unplug(third); usb.unplug(twin); usb.unplug(locked);
        const auto deaf=usb.plug(0x5750,true,true);
        for(int i=0;i<4500 && guns.status().players[0].problem!=GunProblem::switch_failed;++i) { usb.use(deaf,100,100,0); step(); std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
        CHECK(guns.status().players[0].problem==GunProblem::switch_failed);
        { std::lock_guard lock(usb.mutex); CHECK(std::count(usb.sent.begin(),usb.sent.end(),GunCommand{deaf,"ZJ",0})==kGunTries); }
        usb.unplug(deaf); one=usb.plug(0x5750,true); usb.use(one,5,5,0); CHECK(until([&] { return ready(0); }));
    }
    std::lock_guard lock(usb.mutex);
    CHECK(!usb.open); CHECK(usb.guns.at(one).mouse); CHECK(!usb.guns.at(two).mouse);   // a mouse before is a mouse again; the other one never was, as far as anybody knows
}
void screens() {
    std::mt19937 r(11);
    for(int i=0;i<20000;++i) {
        std::vector<DisplayInfo> list(r()%5); const char* names[]={"A","B","C|D"};
        for(size_t n=0;n<list.size();++n) list[n]={uint32_t(100+n),names[r()%3],int(n)*2000,int(r()%3)*100,1280+int(r()%2)*640,720,false};
        if(list.empty()) { CHECK(choose_display(list,"x")==-1); continue; }
        const size_t main=r()%list.size(),wanted=r()%list.size(); list[main].primary=true;
        const auto key=display_key(list[wanted]);
        CHECK(choose_display(list,key)==int(wanted)); CHECK(choose_display(list,"")==int(main)); CHECK(choose_display(list,"gone|0,0|1x1")==int(main));
        auto moved=list; for(auto& d:moved) { d.id+=50; d.x+=77; }                    // another desktop layout: only a name that is there once is still that monitor
        const auto same=std::count_if(list.begin(),list.end(),[&](const DisplayInfo& d) { return d.name==list[wanted].name; });
        CHECK(choose_display(moved,key)==int(same==1 ? wanted : main));
        // Where the gun points on the monitor is where the shot lands in the window.
        const float dw=1000+float(r()%3000),dh=800+float(r()%2000),wx=float(r()%500),wy=float(r()%400),ww=200+float(r()%2000),wh=200+float(r()%2000);
        const GunScreen s{0,0,dw,dh,wx,wy,ww,wh,uint32_t(ww)*2,uint32_t(wh)*2};
        const float u=float(r()%1001)/1000,v=float(r()%1001)/1000;
        const auto at=gun_window_pixel(s,(wx+u*ww)/dw,(wy+v*wh)/dh);
        CHECK(std::abs(at[0]-u*uint32_t(ww)*2)<2 && std::abs(at[1]-v*uint32_t(wh)*2)<2);
    }
}
void config() {
    std::mt19937 r(13);
    for(int i=0;i<2000;++i) {
        GunSettings s; s.recoil=r()%2; s.reload={GunReload(r()%2),GunReload(r()%2)}; s.offscreen={GunOffscreen(r()%3),GunOffscreen(r()%3)}; s.bottom_only=r()%2; s.edge_size=kGunEdgeMin+r()%(kGunEdgeMax-kGunEdgeMin+1);
        for(const auto action:{Action::fire,Action::interact,Action::weapon_next,Action::knife,Action::pause,Action::back}) if(r()%3==0) {
            auto& entries=s.bindings[size_t(action)]; entries.clear(); const unsigned buttons=r()%64;
            for(unsigned b=0;b<6;++b) if(buttons&(1u<<b)) entries.push_back({BindingKind::physical,{PhysicalKind::gun_button,uint16_t(b)},{}});
        }
        keep_gun_reload(s.bindings);
        ConfigDocument d; CHECK(light_gun_from_config(d)==GunSettings{}); store_light_gun(d,s); CHECK(light_gun_from_config(d)==s);
        auto& object=d.properties["lightgun"]; const char* keys[]={"reload","offscreen","edge","edge_size","recoil","bindings","new"}; object[keys[r()%7]]=nlohmann::ordered_json::parse(i%2 ? "\"?\"" : "99");
        bool refused=false; try { light_gun_from_config(d); } catch(const std::invalid_argument&) { refused=true; } CHECK(refused);
    }
}
// Random calibrations: one to four guns, players who shoot, wait, skip, cancel and pull plugs, lost contacts and slow commands. Whatever happens, a gun is told to save only after its
// four shots, a started calibration is saved or cancelled, guns 3 and 4 hear nothing, and at the end every gun is a controller again with the settings it had.
void calibration() {
    std::mt19937 r(23); std::set<GunCalibrationResult> seen; unsigned stopped=0;
    for(int round=0;round<4000;++round) {
        struct Gun { unsigned number; bool plugged=true,mouse=false; std::string reload; bool driven=false; unsigned kicks=0; uint64_t goes=0,back=0; Calibrating calibrating; std::deque<std::pair<GunCommand,uint64_t>> line; };
        std::map<uint64_t,Gun> guns; GunRack rack; GunCalibration c; uint64_t now=1000*ms,id=0;
        const unsigned set=1+r()%15; for(unsigned n=0;n<4;++n) if(set>>n&1) { guns[++id]={n}; rack.arrive(id,kGunVendor,uint16_t(kGunFirstProduct+n),true,now); }
        GunOrders orders; orders.recoil=r()%3; orders.drive=r()%2; orders.offscreen={GunOffscreen(r()%3),GunOffscreen(r()%3)};
        const bool restarts=r()%4!=0,lossy=r()%6==0,careless=r()%4==0; const unsigned pace=1+r()%4; uint64_t started=0,wait=0; std::array<unsigned,2> before{};
        const auto present=[&] { std::array<bool,kGunPlayers> p{}; const auto s=rack.status(); for(unsigned n=0;n<kGunPlayers;++n) p[n]=s.players[n].plays(); return p; };
        const auto step=[&](uint64_t by) {
            now+=by;
            for(auto& [gid,g]:guns) if(!g.line.empty() && now>=g.line.front().second) {   // the command at the head of the line is through
                const auto command=g.line.front().first; g.line.pop_front(); if(!g.line.empty()) g.line.front().second=now+(command.reads.empty() ? 100 : 160)*ms;
                bool ok=g.plugged;
                CHECK(g.number<kGunPlayers);
                if(ok && !command.reads.empty()) { const bool lost=lossy && r()%8==0; const auto saves=g.calibrating.saves; g.calibrating.take(command.reads,g.mouse,lost ? r()%command.reads.size() : ~size_t(0)); ok=!lost;
                    if(g.calibrating.saves!=saves) { CHECK(g.kicks==(orders.recoil ? 4u : 0u)); if(restarts) { g.goes=now+(50+r()%1000)*ms; g.back=g.goes+(200+r()%5000)*ms; } } }
                else if(ok) {
                    CHECK(lossy || !g.calibrating.open || command.text=="Z5");   // a cancel can get lost too
                    if(command.text=="ZM" || command.text=="ZJ") {
                        g.mouse=command.text=="ZM"; GunReport blank; blank.mode=g.mouse ? GunMode::controller : GunMode::mouse; blank.blank=blank.off=true; rack.report(gid,blank,now);
                    } else if(command.text=="ZA" || command.text=="ZB") g.reload=command.text;
                    else if(command.text=="Z5") { CHECK(orders.recoil && g.driven); ++g.kicks; }
                    else if(command.text!="Z6") { CHECK(command.text=="ZS" || command.text=="ZX"); g.driven=command.text=="ZS"; }
                }
                if(command.turn) c.finished(*command.turn,ok,now);
            }
            std::vector<Gun> anew;   // a gun that has saved goes, and comes back as another device in whatever mode
            for(auto& [gid,g]:guns) if(g.back) {
                if(g.plugged && now>=g.goes) { g.plugged=false; g.line.clear(); rack.leave(gid); }
                if(!g.plugged && now>=g.back) { g.back=0; Gun n{g.number}; n.mouse=r()%2; n.calibrating.saves=g.calibrating.saves; anew.push_back(n); }
            }
            for(auto& n:anew) {
                guns[++id]=n; rack.arrive(id,kGunVendor,uint16_t(kGunFirstProduct+n.number),true,now);
                if(n.mouse) { GunReport moved; moved.mode=GunMode::mouse; rack.report(id,moved,now); }
            }
            const auto queue=[&](const GunCommand& command) { auto& line=guns.at(command.id).line; if(line.empty()) line.push_back({command,now+(command.reads.empty() ? 100 : 160)*ms}); else line.push_back({command,0}); };
            for(const auto& o:c.tick(now,present())) {
                const auto command=rack.carry_out(o,orders.recoil);
                if(command && command->id) queue(*command); else if(command && command->turn) c.finished(*command->turn,false,now);
            }
            const auto now_orders=c.active() ? gun_calibration_orders(orders) : orders;
            for(const auto& command:rack.tick(now,now_orders)) queue(command);
        };
        for(int i=0;i<200;++i) step(10*ms);
        for(const auto& [gid,g]:guns) if(g.number<kGunPlayers) CHECK(!g.mouse && g.reload==(orders.offscreen[g.number]==GunOffscreen::aim ? "ZA" : "ZB"));
        const auto playing=present(); c.start(playing,now); started=now; CHECK(c.active()==(playing[0] || playing[1]));
        unsigned last=0; bool cancelled=false;
        while(c.active()) {
            CHECK(now-started<250000*ms);
            const auto& v=c.view();
            if(v.stage==GunCalibrationStage::aim) { if(v.target) CHECK(v.target==last || v.target==last+1); last=v.target; CHECK(v.seconds<=30); }
            if(now>=wait) {
                wait=now+(1+r()%(400*pace))*ms;
                const unsigned n=r()%5 ? v.player : r()%2;
                if(r()%8) { if(c.has_mouse(n) || rack.at_rest(n)) c.trigger(n,now); }
                else if(careless) switch(r()%6) {
                    case 0: c.cancel(now); cancelled=true; break;
                    case 1: c.front(n,now); break;
                    case 2: for(auto& [gid,g]:guns) if(g.number==n && g.plugged) { g.plugged=false; g.line.clear(); g.calibrating.open=false; rack.leave(gid); break; } break;
                    case 3: wait+=r()%40*1000*ms; break;   // nobody shoots
                    default: break;
                }
            }
            step((1+r()%20)*ms);
        }
        stopped+=cancelled;
        for(int i=0;i<900;++i) step(10*ms);
        for(const auto& command:rack.closing()) CHECK(command.text!="ZM");   // none was a mouse before
        for(const auto& [gid,g]:guns) {
            if(g.number>=kGunPlayers) { CHECK(g.line.empty() && !g.calibrating.saves && g.calibrating.reg==0x5A && g.reload.empty()); continue; }
            const auto result=c.view().results[g.number]; seen.insert(result);
            if(!g.plugged) continue;
            CHECK(g.line.empty() && !g.mouse && g.reload==(orders.offscreen[g.number]==GunOffscreen::aim ? "ZA" : "ZB") && g.driven==(orders.drive || !orders.recoil));
            if(!lossy) { CHECK(!g.calibrating.open && !g.calibrating.cancels); CHECK(g.calibrating.saves==(result==GunCalibrationResult::saved)); }
            if(!careless && !lossy && pace==1) CHECK(result==GunCalibrationResult::saved);
        }
    }
    for(const auto want:{GunCalibrationResult::saved,GunCalibrationResult::skipped,GunCalibrationResult::timed_out,GunCalibrationResult::unplugged,GunCalibrationResult::failed}) CHECK(seen.contains(want));
    CHECK(stopped>20);
    // The hold: only a press of its own, without the stick, and long enough.
    for(int round=0;round<3000;++round) {
        GunHold hold; uint64_t at=ms,since=0; bool down=true; unsigned raw=r()%2 ? 4 : 0;
        for(int i=0;i<60;++i) {
            const uint64_t by=(1+r()%700)*ms; at+=by; const auto was=raw;
            if(r()%4==0) raw^=4; const unsigned hat=r()%12==0 ? 1+r()%8 : 0;
            hold.feed(*parse_gun_report(controller(500,500,raw|(r()%2),hat)),at);
            if((raw&4) && !(was&4) && i) since=at;
            if(!(raw&4) || hat) since=0;
            if(i==0) since=0;
            down=since!=0; CHECK((hold.progress(at)>=1)==(down && at-since>=kGunHoldTime));
            if(r()%20==0) { hold.reset(); since=0; if(!(raw&4)) hold.feed(*parse_gun_report(controller(500,500,0)),at); }
        }
    }
    for(unsigned b=0;b<256;++b) for(const unsigned start:{0u,0xB0u,0xFEu}) { Calibrating g; g.reg=start; for(const auto read:gun_calibration_reads(uint8_t(b))) g.read(read); CHECK(g.reg==b); }
}
// The whole way with the game's own threads: held on the title, gun 1 calibrated, gun 2 skipped, and not one press reaches the game.
void calibration_live() {
    FakeUsb usb; NativeInput first,second; GunSettings settings; const GunScreen screen{0,0,1000,1000,0,0,1000,1000,1000,1000}; uint64_t one=0,two=0;
    for(auto* i:{&first,&second}) { i->focus(true); i->context(InputContext::menu); }
    {
        LightGunInput guns([&] { return std::make_unique<FakeTransport>(usb); });
        one=usb.plug(0x5750,false); two=usb.plug(0x5751,false);
        const auto step=[&] { guns.update({LightGunInput::Player{&first,false},LightGunInput::Player{&second,false}},true,screen,settings); std::this_thread::sleep_for(std::chrono::milliseconds(1)); };
        const auto quiet=[&] { const auto a=first.consume_actions(),b=second.consume_actions(); CHECK(!a.pressed && !b.pressed); };
        const auto stage=[&] { step(); quiet(); return guns.calibration().view.stage; };
        CHECK(until([&] { step(); const auto s=guns.status(); return s.players[0].present && s.players[1].present; }));
        usb.use(one,500,500,0); usb.use(two,500,500,0); for(int i=0;i<700;++i) step(); quiet();
        guns.offer_calibration(true); step(); CHECK(guns.calibration().offered);
        usb.use(one,500,500,4); for(int i=0;i<200;++i) { step(); quiet(); } usb.use(one,500,500,0); for(int i=0;i<20;++i) step(); CHECK(guns.calibration().hold==0);   // too short
        usb.use(one,500,500,4); CHECK(until([&] { step(); quiet(); return guns.take_hold(); })); guns.calibrate(); usb.use(one,500,500,0);
        CHECK(until([&] { if(stage()!=GunCalibrationStage::ready) return true; usb.use(one,500,500,1); usb.use(one,500,500,0); usb.use(two,500,500,1); usb.use(two,500,500,0); return false; }));
        CHECK(until([&] { const auto now=stage(); if(now==GunCalibrationStage::aim) { usb.use(one,500,500,1); usb.use(one,500,500,0); } return now==GunCalibrationStage::saving; }));
        CHECK(until([&] { return stage()==GunCalibrationStage::ready && guns.calibration().view.player==1; }));
        usb.use(two,500,500,4); CHECK(until([&] { return stage()==GunCalibrationStage::check; })); usb.use(two,500,500,0); CHECK(guns.calibration().view.results[0]==GunCalibrationResult::saved);
        CHECK(until([&] { stage(); std::lock_guard lock(usb.mutex); return !usb.guns.at(one).mouse; }));
        usb.use(one,500,500,5); CHECK(until([&] { return stage()==GunCalibrationStage::idle; }));                                  // the front button ends it, and what is held then is no press
        for(int i=0;i<50;++i) { step(); quiet(); }
        guns.offer_calibration(false); usb.use(one,500,500,0); step();
        CHECK(until([&] { usb.use(one,500,500,1); usb.use(one,500,500,0); step(); return first.consume_actions().pressed!=0; }));   // and it plays again
        std::lock_guard lock(usb.mutex); CHECK(usb.guns.at(one).calibrating.saves==1 && !usb.guns.at(two).calibrating.saves && usb.guns.at(two).calibrating.reg==0x5A);
    }
}
// The ends that go wrong: quitting in the middle of a calibration, right after a gun came, with a port nobody may open; and a gun whose place its twin takes with the trigger held.
void hard_ends() {
    std::mt19937 r(17); const GunScreen screen{0,0,1000,1000,0,0,1000,1000,1000,1000}; unsigned open_ends=0;
    for(int round=0;round<14;++round) {
        FakeUsb usb; NativeInput input; input.focus(true); input.context(InputContext::menu); GunSettings settings; settings.offscreen[0]=round%2 ? GunOffscreen::aim : GunOffscreen::off;
        const bool was_mouse=round%3==0; uint64_t gun=0;
        {
            LightGunInput guns([&] { return std::make_unique<FakeTransport>(usb); });
            guns.ammo(true,{});
            const auto step=[&] { guns.update({LightGunInput::Player{&input,false},{}},true,screen,settings); std::this_thread::sleep_for(std::chrono::milliseconds(1)); };
            gun=usb.plug(0x5750,was_mouse); if(was_mouse) usb.use(gun,3,3,0);
            if(round>=8) { { std::lock_guard lock(usb.mutex); usb.guns.at(gun).port_after=1+int(r()%6); } for(unsigned i=r()%700;i--;) step(); continue; }   // quits before the port is there
            CHECK(until([&] { step(); std::lock_guard lock(usb.mutex); return usb.guns.at(gun).driven; }));
            for(int i=0;i<150;++i) step();
            guns.calibrate(); const unsigned shots=r()%4;
            CHECK(until([&] { step(); const auto v=guns.calibration().view; if(v.stage==GunCalibrationStage::aim && v.target>=shots) return true; usb.use(gun,500,500,1); usb.use(gun,500,500,0); return false; }));
            if(round%2) { usb.use(gun,500,500,1); for(int i=0;i<10;++i) step(); }   // a byte is on its way
        }
        std::lock_guard lock(usb.mutex); const auto& g=usb.guns.at(gun);
        open_ends+=g.calibrating.open; CHECK(!g.driven && !g.calibrating.saves && !(g.own_reload && round<8)); CHECK(g.mouse==was_mouse);
    }
    CHECK(!open_ends);
    FakeUsb usb; NativeInput input; input.focus(true); input.context(InputContext::gameplay); GunSettings settings;
    LightGunInput guns([&] { return std::make_unique<FakeTransport>(usb); });
    const auto step=[&] { guns.update({LightGunInput::Player{&input,true},{}},true,screen,settings); };
    const auto first=usb.plug(0x5750,false); usb.use(first,500,500,0); CHECK(until([&] { step(); return guns.status().players[0].mode==GunMode::controller; }));
    usb.plug(0x5750,false); CHECK(until([&] { step(); return guns.status().same_number; }));
    usb.use(first,500,500,1); CHECK(until([&] { step(); return input.consume_actions().held!=0; }));
    usb.unplug(first); CHECK(until([&] { step(); return !guns.status().same_number; })); step(); CHECK(input.consume_actions().held==0);
    // A port that never opens: said so, still playing as the controller it is, and told everything once it opens.
    GunRack rack; rack.arrive(7,0x0483,0x5750,true,0); GunOrders o; o.drive=true; uint64_t now=kGunListen;
    const auto ticks=[&](uint64_t ms_) { std::string all; for(const uint64_t end=now+ms_*ms;now<end;now+=5*ms) for(const auto& c:rack.tick(now,o)) all+=c.text; return all; };
    const auto before=ticks(1000); CHECK(before.starts_with("ZJ") && before.find("ZS")!=before.npos);
    rack.report(7,*parse_gun_report(controller(500,500,0)),now); rack.carried(7,false,now); rack.refused(7,now);
    CHECK(rack.status().players[0].problem==GunProblem::no_commands && rack.status().players[0].plays());
    CHECK(ticks(4000).empty() && ticks(3000)==before); rack.carried(7,true,now); CHECK(rack.status().players[0].problem==GunProblem::none);
}
}
#ifndef _WIN32
// A random tree like Linux's /sys, with hubs, other devices and half-built guns, against what was put into it.
void sysfs_tree() {
    namespace fs=std::filesystem;
    std::mt19937 random(575);
    const auto pick=[&](unsigned n) { return unsigned(random()%n); };
    const auto root=fs::temp_directory_path()/("uc_gun_sysfs_"+std::to_string(std::random_device{}()));
    const auto put=[](const fs::path& at,const std::string& text) { std::ofstream(at,std::ios::binary)<<text; };
    for(unsigned round=0;round<60;++round) {
        fs::remove_all(root); fs::create_directories(root/"links");
        struct Want { unsigned bus,address,product,maker,name; std::string hidraw,tty; }; std::map<std::string,Want> wanted;
        std::vector<std::pair<std::string,fs::path>> places{{"1",root/"devices"/"usb1"},{"2",root/"devices"/"usb2"}};
        for(const auto& [name,path]:places) fs::create_directories(path);
        unsigned node=0;
        for(unsigned device=0,count=pick(7);device<count;++device) {
            const auto [parent,where]=places[pick(unsigned(places.size()))];
            const std::string name=parent+(parent.size()==1 ? "-" : ".")+std::to_string(device+1); const auto at=where/name;
            fs::create_directories(at);
            const bool gun=pick(3)!=0; const unsigned product=gun ? 0x5750+pick(4) : pick(2) ? 0x5740 : 0x5754;
            char hex[8]; std::snprintf(hex,sizeof hex,"%04x",product);
            Want want{unsigned(parent[0]-'0'),device+2,product,pick(4),pick(4),{},{}};
            put(at/"idVendor","0483\n"); put(at/"idProduct",std::string(hex)+"\n"); put(at/"busnum",std::to_string(want.bus)+"\n"); put(at/"devnum",std::to_string(want.address)+"\n");
            std::string descriptor(60,char(0)); descriptor[0]=18; descriptor[1]=1; descriptor[14]=char(want.maker); descriptor[15]=char(want.name); put(at/"descriptors",descriptor);
            if(pick(4)) { want.hidraw="hidraw"+std::to_string(++node); fs::create_directories(at/(name+":1.0")/"0003:0483:5750.0001"/"hidraw"/want.hidraw); }
            fs::create_directories(at/(name+":1.0")/"0003:0483:5750.0001"/"input"/"input7"/"event3");
            fs::create_directory_symlink(where,at/(name+":1.0")/"subsystem");
            if(const unsigned kind=pick(3)) {
                want.tty=(kind==1 ? "ttyACM" : "ttyUSB")+std::to_string(++node);
                fs::create_directories(kind==1 ? at/(name+":1.1")/"tty"/want.tty : at/(name+":1.2")/want.tty/"tty"/want.tty);
            }
            fs::create_directory_symlink(at,root/"links"/name); fs::create_directory_symlink(at/(name+":1.0"),root/"links"/(name+":1.0"));
            places.push_back({name,at});   // what comes next may hang behind it
            if(gun) wanted[name]=want;
        }
        const auto found=scan_gun_nodes(root/"links");
        CHECK(found.size()==wanted.size());
        for(const auto& gun:found) {
            const auto at=wanted.find(gun.device.filename().string()); CHECK(at!=wanted.end()); const Want& want=at->second;
            CHECK(gun.vendor==kGunVendor && gun.product==want.product && gun.bus==want.bus && gun.address==want.address);
            CHECK(gun.maker_string==want.maker && gun.product_string==want.name && gun.hidraw==want.hidraw && gun_serial_port(gun.device)==want.tty);
        }
    }
    fs::remove_all(root);
    CHECK(scan_gun_nodes(root).empty());
}
#endif
// What Windows makes of the gun's mouse reports, turned back: the same reports as the gun sent.
void windows_mouse() {
    std::mt19937 random(1); auto& mouse=GunMouse::instance();
    CHECK(!mouse.feed(0x5750,true,1,1,1,0) && mouse.take().empty() && !mouse.wanted());
    mouse.claim(0x5750,true); mouse.claim(0x5751,true); CHECK(!mouse.wanted()); mouse.listen(0x5751,std::chrono::seconds(60)); CHECK(mouse.wanted());
    std::array<uint8_t,2> held{};
    for(unsigned i=0;i<20000;++i) {
        const unsigned n=random()%2; const uint8_t now=uint8_t(random()%8),before=std::exchange(held[n],now); const unsigned x=random()%1024,y=random()%768;
        const long up=long(random()%2)*32767;   // rounded down or to the nearest
        CHECK(mouse.feed(uint16_t(0x5750+n),true,(long(x)*65535+up*1023/65535)/1023,(long(y)*65535+up*767/65535)/767,uint8_t(now&~before),uint8_t(before&~now)));
        const auto got=mouse.take(); CHECK(got.size()==1 && got[0].product==0x5750+n);
        const std::array<uint8_t,6> sent{1,now,uint8_t(x),uint8_t(x>>8),uint8_t(y),uint8_t(y>>8)};
        CHECK(got[0].bytes==sent);
    }
    mouse.claim(0x5751,false); CHECK(!mouse.wanted() && !mouse.feed(0x5751,true,0,0,0,0));
    CHECK(gun_product_of(L"\\\\?\\hid#vid_0483&pid_5751&mi_00&col01#8")==0x5751 && !gun_product_of(L"VID_0483&PID_5754") && !gun_product_of(L"VID_0483&PID_575") && !gun_product_of(L""));
}
int main() {
    windows_mouse();
#ifndef _WIN32
    sysfs_tree();
#endif
    std::thread waits[]={std::thread(devices),std::thread(calibration_live),std::thread(hard_ends)};   // these run in real time, each with guns of its own
    for(unsigned seed=1;seed<=300;++seed) magazine(seed);
    parser(); screens(); config(); ammo(); calibration();
    for(auto& wait:waits) wait.join();
}
