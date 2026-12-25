#include "light_gun.h"
#include <algorithm>
namespace uc {
namespace {
constexpr uint32_t bit(GunButton b) { return 1u<<unsigned(b); }
constexpr uint64_t ms=1000000ull;
// Measured on the gun: release to strike takes about 0.8 s, and the blow throws the aim over most of the screen. The sight stands still for that long, but a player who
// takes the magazine out and waits must be able to aim again.
constexpr uint64_t kReleaseHold=1200*ms,kStrikeHold=250*ms;
constexpr uint64_t kStrikeRepeat=600*ms;   // one blow closes the contact twice (58 ms, then again 0.3 s later)
}
std::optional<unsigned> gun_player(uint16_t vendor,uint16_t product) {
    if(vendor!=kGunVendor || product<kGunFirstProduct || product>=kGunFirstProduct+kGunProducts) return std::nullopt;
    return unsigned(product-kGunFirstProduct);
}
std::optional<GunReport> parse_gun_report(std::span<const uint8_t> r) {
    if(r.empty()) return std::nullopt;
    const auto word=[&](size_t at) { return unsigned(r[at])|unsigned(r[at+1])<<8; };
    GunReport out;
    out.blank=std::all_of(r.begin()+1,r.end(),[](uint8_t b) { return b==0; });
    if(r[0]==3 && r.size()>=8) {
        out.mode=GunMode::controller; out.off=word(1)==0 && word(3)==0; out.aimed=!out.off;
        out.x=std::min(1.f,word(1)/1023.f); out.y=std::min(1.f,word(3)/1023.f);
        out.buttons=r[5]&0x3F;                                       // the bits are in GunButton's order
        static constexpr int8_t dx[9]={0,0,1,1,1,0,-1,-1,-1},dy[9]={0,-1,-1,0,1,1,1,0,-1};
        if(r[7]<9) out.stick={dx[r[7]],dy[r[7]]};
        return out;
    }
    if(r[0]==1 && r.size()>=6) { out.mode=GunMode::mouse; out.buttons=r[1]&1; return out; }    // the trigger only, for the calibration: in this mode the system has the gun as a mouse
    if(r[0]==2 && r.size()>=2) { out.mode=GunMode::mouse; return out; }
    return std::nullopt;
}
GunPlay gun_play(const GunSettings& s,unsigned player,bool gameplay) {
    const auto buttons=[&](Action action) {
        uint32_t mask=0;
        for(const auto& b:s.bindings[size_t(action)]) if(b.input.kind==PhysicalKind::gun_button && b.input.code<unsigned(GunButton::count)) mask|=1u<<b.input.code;
        return mask;
    };
    GunPlay play{gameplay,s.offscreen[player],s.reload[player],buttons(Action::fire),buttons(Action::weapon_next)|buttons(Action::weapon_previous)};
    const Binding both{BindingKind::physical,{PhysicalKind::gun_button,kGunBoth},{}};
    play.both=!((play.fire|play.weapon)&(bit(GunButton::front)|bit(GunButton::rear))) &&   // a shot never waits
        std::any_of(s.bindings.begin(),s.bindings.end(),[&](const auto& entries) { return std::find(entries.begin(),entries.end(),both)!=entries.end(); });
    return play;
}
bool gun_off_screen(float x,float y,const GunSettings& s) {
    const float edge=s.edge_size/100.f;
    return y>=1-edge || (!s.bottom_only && (y<=edge || x<=edge || x>=1-edge));
}
void GunState::reload(std::vector<GunOutput>& out) { magazine_out_=false; out.push_back({GunOutput::Kind::reload}); }
void GunState::send(GunButton b,bool down,std::vector<GunOutput>& out) {
    if(bool(sent_&bit(b))==down) return;
    sent_^=bit(b); out.push_back({GunOutput::Kind::button,b,down});
}
void GunState::sides(uint32_t pressed,uint32_t released,uint64_t now,bool both,std::vector<GunOutput>& out) {
    constexpr uint32_t front=bit(GunButton::front),rear=bit(GunButton::rear);
    if((released&rear) && rear_at_) { send(GunButton::rear,true,out); rear_at_=0; }   // a tap shorter than the wait
    if(released&(front|rear)) send(GunButton::both,false,out);
    if(released&front) send(GunButton::front,false,out);
    if(released&rear) send(GunButton::rear,false,out);
    if(both && (pressed&(front|rear)) && (raw_&front) && (raw_&rear) && !(sent_&rear)) {
        rear_at_=0; send(GunButton::front,false,out); send(GunButton::both,true,out);
        return;
    }
    if(pressed&front) send(GunButton::front,true,out);
    if(pressed&rear) { if(both) rear_at_=now; else send(GunButton::rear,true,out); }
}
void GunState::feed(const GunReport& r,uint64_t now,const GunPlay& play,const GunSettings& s,std::vector<GunOutput>& out) {
    if(r.mode!=GunMode::controller) return;
    tick(now,play,s,out);                          // what the time before this report brought
    const uint32_t pressed=r.buttons&~raw_,released=raw_&~r.buttons;
    raw_=r.buttons;
    bool blow=pressed&bit(GunButton::strike);
    if(blow && strike_at_ && now-strike_at_<kStrikeRepeat) blow=false;
    if(blow) strike_at_=now;
    off_=r.off || (r.aimed && gun_off_screen(r.x,r.y,s));
    // The gun's own off-screen reload (command ZA) arrives as a reload button while the gun points off the screen: the whole reload at once.
    const bool own=play.gameplay && play.offscreen==GunOffscreen::aim && off_ && (blow || (pressed&bit(GunButton::mag_release)));
    if(own) reload(out);
    else if(play.gameplay) {
        if((pressed&bit(GunButton::mag_release)) && play.reload==GunReload::magazine) { magazine_out_=true; hold_until_=now+kReleaseHold; held_=true; }
        if(blow && (magazine_out_ || play.reload==GunReload::button)) { reload(out); hold_until_=now+kStrikeHold; held_=true; }   // with the magazine in, a blow is only a blow (the counter)
    }
    if(r.aimed) {
        x_=r.x; y_=r.y;
        if(held_) waiting_=true; else out.push_back({GunOutput::Kind::aim,{},false,x_,y_});   // before the buttons: a shot goes where the gun points now
    }
    uint32_t down=pressed;                         // what the game is told
    if(!blow || own) down&=~bit(GunButton::strike);
    if(play.gameplay && (down&play.weapon)) magazine_out_=false;   // the next weapon has a magazine of its own
    if((down&play.fire) && off_ && play.gameplay && play.offscreen==GunOffscreen::shoot) { reload(out); down&=~play.fire; }   // the game never sees that shot
    for(unsigned b=0;b<unsigned(GunButton::count);++b) {
        const auto button=GunButton(b);
        if(button==GunButton::front || button==GunButton::rear) continue;
        if(released&bit(button)) send(button,false,out);
        if(down&bit(button)) send(button,true,out);
    }
    sides(down,released,now,play.both,out);
    if(r.stick!=stick_) { stick_=r.stick; out.push_back({GunOutput::Kind::stick,{},false,float(stick_[0]),float(stick_[1])}); }
}
void GunState::tick(uint64_t now,const GunPlay& play,const GunSettings& s,std::vector<GunOutput>& out) {
    if(!play.gameplay || play.reload!=GunReload::magazine) magazine_out_=false;
    if(!play.gameplay) hold_until_=0;
    if(rear_at_ && now>=rear_at_+kGunBothWait) { rear_at_=0; send(GunButton::rear,true,out); }
    if(held_ && now>=hold_until_) {
        held_=false; out.push_back({GunOutput::Kind::lift});
        if(waiting_) out.push_back({GunOutput::Kind::aim,{},false,x_,y_});
        waiting_=false;
    }
}
void GunState::reset(std::vector<GunOutput>& out) {
    for(unsigned b=0;b<unsigned(GunButton::count);++b) send(GunButton(b),false,out);
    send(GunButton::both,false,out);
    if(stick_[0] || stick_[1]) out.push_back({GunOutput::Kind::stick});
    out.push_back({GunOutput::Kind::lift});
    *this=GunState{};
}
}
