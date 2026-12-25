#include "light_gun_rack.h"
#include <algorithm>
#include <utility>
namespace lightgun {
const GunRack::Gun* GunRack::player(unsigned number) const {
    const auto at=std::find_if(guns_.begin(),guns_.end(),[&](const Gun& g) { return g.number==number; });   // the first that came
    return at==guns_.end() ? nullptr : &*at;
}
GunRack::Gun* GunRack::player(unsigned number) { return const_cast<Gun*>(std::as_const(*this).player(number)); }
void GunRack::arrive(uint64_t id,uint16_t vendor,uint16_t product,bool readable,uint64_t now) {
    const auto number=gun_player(vendor,product);
    if(!number) return;
    leave(id);
    Gun gun; gun.id=id; gun.number=*number; gun.readable=readable; gun.arrived=now;
    if(*number<kGunPlayers) if(auto& before=before_[*number]) { gun.was_mouse=*before; gun.known=gun.returned=true; before.reset(); }
    guns_.push_back(gun);
}
void GunRack::leave(uint64_t id) {
    for(const auto& gun:guns_) if(gun.id==id && gun.taken) before_[gun.number]=gun.was_mouse;
    std::erase_if(guns_,[&](const Gun& g) { return g.id==id; });
}
std::optional<unsigned> GunRack::report(uint64_t id,const GunReport& r,uint64_t now) {
    const auto at=std::find_if(guns_.begin(),guns_.end(),[&](const Gun& g) { return g.id==id; });
    if(at==guns_.end() || at->number>=kGunPlayers || player(at->number)!=&*at) return std::nullopt;
    Gun& gun=*at;
    if(gun.taken) return std::nullopt;
    if(r.mode==GunMode::mouse) {
        if(r.blank) return std::nullopt;                                    // follows every mode command: says nothing
        if(!gun.sent) gun.was_mouse=gun.known ? gun.was_mouse : true;
        else if(now-gun.sent<kGunSettle) return std::nullopt;
        if(gun.mode==GunMode::controller) { gun.tries=0; gun.failed=false; }   // switched by hand while playing: asked again
        gun.mode=GunMode::mouse; gun.mouse_again=gun.sent!=0;
        return std::nullopt;
    }
    if(!r.blank || r.buttons) { gun.mode=GunMode::controller; gun.mouse_again=false; gun.failed=false; }
    return gun.number;
}
uint64_t GunRack::locked_time(unsigned n,uint64_t now) {
    auto& locks=locks_[n]; uint64_t sum=0; const uint64_t since=now>kGunLockSpan ? now-kGunLockSpan : 0;
    std::erase_if(locks,[&](const Lock& l) { return l.to && l.to<=since; });
    for(const auto& l:locks) sum+=(l.to ? l.to : now)-std::max(l.from,since);
    return sum;
}
void GunRack::unlock(Gun& gun,uint64_t now) {
    gun.locked=false;
    if(auto& locks=locks_[gun.number]; !locks.empty() && !locks.back().to) locks.back().to=now;
}
std::string GunRack::show(Gun& gun,const GunAmmo& ammo,uint64_t now) {
    if(!ammo.known || ammo.reloading || !ammo.capacity || gun.shown==ammo) return {};
    const auto before=std::exchange(gun.shown,ammo);
    const bool other=!before || before->weapon!=ammo.weapon;
    if(!ammo.left) {
        if(gun.locked) return {};                 // once only: a repeated Z0 would keep the gun from letting go by itself, which it does after ten seconds
        if(locked_time(gun.number,now)+kGunLockLeast>kGunLockLimit) return !other && before->left ? "Z1" : "";   // too warm to lock: the last shot is an ordinary kick
        gun.locked=true; locks_[gun.number].push_back({now,0}); return "Z0";
    }
    if(gun.locked || (ammo.left>=ammo.capacity && (other || before->left<ammo.left))) { unlock(gun,now); return "Z6"; }
    if(!other && before->left==ammo.left) return {};
    return {'Z',char('0'+std::clamp<uint64_t>((uint64_t(ammo.left)*5+ammo.capacity-1)/ammo.capacity,1,5))};
}
std::vector<GunCommand> GunRack::tick(uint64_t now,const GunOrders& orders) {
    std::vector<GunCommand> out;
    for(unsigned n=0;n<kGunPlayers;++n) {
        Gun* gun=player(n);
        if((!gun || !gun->locked) && !locks_[n].empty() && !locks_[n].back().to) locks_[n].back().to=now;   // unplugged while locked
        if(!gun || gun->taken || !gun->readable || now-gun->arrived<kGunListen || now<gun->next) continue;
        std::string text;
        if(gun->locked && locked_time(n,now)>=kGunLockLimit) {   // before anything else
            unlock(*gun,now); gun->next=now+kGunPause; out.push_back({gun->id,"Z6",n}); continue;
        }
        const bool first=!gun->sent,again=gun->mouse_again && !gun->blocked && now-gun->sent>=kGunRetry;
        if(first || again || gun->returned) {
            gun->returned=false;
            if(gun->tries>=kGunTries) gun->failed=true;
            else { ++gun->tries; gun->sent=now; gun->mouse_again=false; text="ZJ"; }
        }
        const bool own=orders.offscreen[n]==GunOffscreen::aim;
        if(text.empty() && gun->own_reload!=own) { gun->own_reload=own; text=own ? "ZA" : "ZB"; }
        if(text.empty() && !gun->cleared) { gun->cleared=true; text="ZX"; }
        const bool drive=orders.drive || !orders.recoil;
        if(text.empty() && gun->driven!=drive) {
            if(!drive && gun->locked) { unlock(*gun,now); text="Z6"; }
            else { gun->driven=drive; gun->shown.reset(); text=drive ? "ZS" : "ZX"; }
        }
        if(!orders.recoil || !orders.drive) {
            if(text.empty() && gun->locked) { unlock(*gun,now); text="Z6"; }
            gun->shown.reset();
        } else if(text.empty() && gun->driven) text=show(*gun,orders.ammo[n],now);   // several shots within one pause are one kick with the newest count
        if(!text.empty()) { gun->next=now+kGunPause; out.push_back({gun->id,std::move(text),n}); }
    }
    return out;
}
void GunRack::carried(uint64_t id,bool ok,uint64_t now) {
    for(auto& gun:guns_) if(gun.id==id) {
        if(ok && gun.blocked && gun.sent) gun.sent=now;   // the switch happens now, not when it was asked for
        gun.blocked=!ok; if(ok) gun.no_commands=false;
    }
}
void GunRack::refused(uint64_t id,uint64_t now) {
    for(auto& gun:guns_) if(gun.id==id) {
        if(gun.locked) unlock(gun,now);
        gun.no_commands=true; gun.next=now+5000000000ull;
        gun.returned=true; gun.tries=0; gun.own_reload.reset(); gun.cleared=gun.driven=false; gun.shown.reset();
    }
}
bool GunRack::just_came(uint64_t id,uint64_t now) const { return std::any_of(guns_.begin(),guns_.end(),[&](const Gun& g) { return g.id==id && now-g.arrived<kGunPortLate; }); }
std::vector<GunCommand> GunRack::closing() const {
    std::vector<GunCommand> out;
    for(const auto& gun:guns_) {
        if(gun.locked) out.push_back({gun.id,"Z6",gun.number});
        if(gun.sent && (gun.driven || !gun.cleared)) out.push_back({gun.id,"ZX",gun.number});   // also when its state is not known, as right after a calibration
        if(gun.sent && gun.own_reload!=false) out.push_back({gun.id,"ZB",gun.number});
        if(gun.was_mouse && gun.sent) out.push_back({gun.id,"ZM",gun.number});
        else if(gun.taken || gun.returned) out.push_back({gun.id,"ZJ",gun.number});   // the calibration made it a mouse, not the player
    }
    return out;
}
std::optional<unsigned> GunRack::number(uint64_t id) const {
    for(unsigned n=0;n<kGunPlayers;++n) if(const Gun* gun=player(n); gun && gun->id==id) return n;
    return std::nullopt;
}
bool GunRack::at_rest(unsigned n) const { const Gun* gun=player(n); return gun && !gun->taken && !gun->returned && gun->sent && gun->own_reload && gun->cleared && gun->driven && !gun->locked; }
GunOrders gun_calibration_orders(GunOrders orders) {
    orders.drive=true; orders.ammo.fill({true,false,~0u,1,1});   // a full weapon of its own: lets a locked slide go
    return orders;
}
std::optional<GunCommand> GunRack::carry_out(const GunCalibrationOrder& o,bool recoil) {
    using Kind=GunCalibrationOrder::Kind;
    Gun* gun=player(o.player); GunCommand command{gun ? gun->id : 0,"ZM",o.player,{},o.turn};   // 0 is no gun: the answer is then that it failed
    switch(o.kind) {
    case Kind::mouse: if(gun) gun->taken=true; return command;
    case Kind::clear: command.text="clear"; command.reads=gun_register_clear(); return command;
    case Kind::byte: { const char* digits="0123456789ABCDEF"; command.text={digits[o.byte>>4],digits[o.byte&15]}; command.reads=gun_calibration_reads(o.byte); return command; }
    case Kind::kick: if(!gun || !recoil) return std::nullopt; return GunCommand{gun->id,"Z5",o.player};
    case Kind::back: break;
    }
    if(gun && gun->taken) { gun->taken=false; gun->returned=true; gun->tries=0; gun->failed=gun->mouse_again=false; gun->own_reload.reset(); gun->cleared=gun->driven=false; gun->shown.reset(); }
    return std::nullopt;
}
GunStatus GunRack::status() const {
    GunStatus s;
    for(const auto& gun:guns_) {
        if(gun.number>=kGunPlayers) { s.bad_number=true; continue; }
        if(player(gun.number)!=&gun) { s.same_number=true; continue; }
        s.players[gun.number]={true,gun.mode,!gun.readable ? GunProblem::no_access : gun.failed ? GunProblem::switch_failed : gun.no_commands ? GunProblem::no_commands : GunProblem::none,gun.id};
    }
    return s;
}
}
