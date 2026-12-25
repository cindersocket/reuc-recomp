#include "gun_settings.h"
#include <algorithm>
namespace uc {
GunPlay gun_play(const GunSettings& s,unsigned player,bool gameplay) {
    const auto buttons=[&](Action action) {
        uint32_t mask=0;
        for(const auto& b:s.bindings[size_t(action)]) if(b.input.kind==PhysicalKind::gun_button && b.input.code<unsigned(GunButton::count)) mask|=1u<<b.input.code;
        return mask;
    };
    GunPlay play=lightgun::gun_play(s,player,gameplay); play.fire=buttons(Action::fire); play.weapon=buttons(Action::weapon_next)|buttons(Action::weapon_previous);
    const Binding both{BindingKind::physical,{PhysicalKind::gun_button,kGunBoth},{}};
    play.both=!((play.fire|play.weapon)&(1u<<unsigned(GunButton::front)|1u<<unsigned(GunButton::rear))) &&   // a shot never waits
        std::any_of(s.bindings.begin(),s.bindings.end(),[&](const auto& entries) { return std::find(entries.begin(),entries.end(),both)!=entries.end(); });
    return play;
}
}
