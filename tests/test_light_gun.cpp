// The light guns against simple models of what they must do, on random input: the reports, the magazine, the players, the mode switch, the monitor choice, the config object.
#include "check.h"
#include "display_choice.h"
#include "light_gun_config.h"
#include "light_gun_input.h"
#include "native_input.h"
#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <random>
#include <set>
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
        const bool off=(x==0 && y==0) || gun_off_screen(std::min(1.f,x/1023.f),std::min(1.f,y/1023.f),s);
        bool blow=pressed&8; if(blow && last_blow && now-last_blow<600*ms) blow=false; if(blow) last_blow=now;
        if(!in_play || play.reload!=GunReload::magazine) out_of_gun=false;
        int expected=0; bool shot=pressed&1;
        if(in_play) {
            if(play.offscreen==GunOffscreen::aim && off && (blow || (pressed&2))) { expected=1; out_of_gun=false; }
            else {
                if((pressed&2) && play.reload==GunReload::magazine) out_of_gun=true;
                if(blow && (out_of_gun || play.reload==GunReload::button)) { expected=1; out_of_gun=false; }
            }
            if(shot && off && play.offscreen==GunOffscreen::shoot) { ++expected; out_of_gun=false; shot=false; }
        }
        out.clear(); gun.feed(*report,now,play,s,out);
        int seen=0; bool fired=false;
        for(const auto& o:out) {
            if(o.kind==GunOutput::Kind::reload) ++seen;
            if(o.kind==GunOutput::Kind::button) {
                CHECK(held.contains(unsigned(o.button))!=o.down);          // never twice the same way
                if(o.down) held.insert(unsigned(o.button)); else held.erase(unsigned(o.button));
                if(o.button==GunButton::trigger && o.down) fired=true;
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
// Guns that behave as measured: a mode command changes the reports and is followed by blank ones; the numbers are the players'; both have one serial number, so only the id differs.
struct FakeGun { uint16_t product; bool mouse,deaf,own_reload=true; };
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
    bool command(uint64_t id,std::string_view text) override {
        std::lock_guard lock(usb.mutex); usb.sent.push_back({id,std::string(text)});
        const auto at=usb.guns.find(id); if(at==usb.guns.end()) return false;
        auto& gun=at->second; GunEvent e; e.id=id;
        if(text=="ZA" || text=="ZB") { gun.own_reload=text=="ZA"; return true; }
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
        ConfigDocument d; CHECK(light_gun_from_config(d)==GunSettings{}); store_light_gun(d,s); CHECK(light_gun_from_config(d)==s);
        auto& object=d.properties["lightgun"]; const char* keys[]={"reload","offscreen","edge","edge_size","recoil","new"}; object[keys[r()%6]]=nlohmann::ordered_json::parse(i%2 ? "\"?\"" : "99");
        bool refused=false; try { light_gun_from_config(d); } catch(const std::invalid_argument&) { refused=true; } CHECK(refused);
    }
}
}
int main() { for(unsigned seed=1;seed<=300;++seed) magazine(seed); parser(); screens(); config(); ammo(); devices(); }
