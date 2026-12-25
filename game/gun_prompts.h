#pragma once
#include "gun_pictures.h"
#include "gun_settings.h"
namespace uc {
// What a player with an empty weapon has to do next: off the screen when that is switched on, else the magazine's two steps or the single strike.
constexpr GunReloadHint gun_reload_hint(const GunSettings& s,unsigned player,bool magazine_out) {
    switch(s.offscreen[player]) {
    case GunOffscreen::shoot: return GunReloadHint::shoot_off;
    case GunOffscreen::aim: return GunReloadHint::aim_off;
    case GunOffscreen::off: break;
    }
    return s.reload[player]==GunReload::magazine && !magazine_out ? GunReloadHint::release : GunReloadHint::strike;
}
}
