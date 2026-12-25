#pragma once
#include "input_bindings.h"
#include "light_gun.h"
namespace uc {
// The light guns (lightgun/, a library that knows no game) in this game: the player's choices and the table of what the gun's controls do.
using namespace lightgun;
static_assert(unsigned(GunButton::both)==kGunBoth && unsigned(GunButton::count)==kGunReload);
struct GunSettings : GunOptions {
    Bindings bindings=default_gun_bindings();   // for both players' guns
    bool operator==(const GunSettings&) const=default;
};
GunPlay gun_play(const GunSettings&,unsigned player,bool gameplay);   // the library's, with the buttons of the table
}
