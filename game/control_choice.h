#pragma once
#include "gun_prompts.h"
#include "gun_glyphs.h"
#include "device_texts.h"
#include "options.h"
namespace uc {
// The three buttons a player has on the game's own Key Configuration page, as settings of the port. A light gun: reload by magazine release and palm strike, by the strike alone, or by a
// shot off the screen. Any other device: the buttons as they come, Shoot and Action swapped, or a reload by a shot at the edge of the screen (the first player's only).
inline bool shoot_and_action_swapped(const Bindings& table,const Bindings& defaults) {
    const auto& fire=table[size_t(Action::fire)]; const auto& usual=defaults[size_t(Action::interact)];
    return !fire.empty() && !usual.empty() && fire.front()==usual.front();
}
inline void swap_shoot_and_action(Bindings& table) { std::swap(table[size_t(Action::fire)],table[size_t(Action::interact)]); }
inline uint8_t gun_choice(const GunSettings& s,unsigned player) { return s.offscreen[player]==GunOffscreen::shoot ? 2 : s.reload[player]==GunReload::button ? 1 : 0; }
inline void choose_gun_reload(GunSettings& s,unsigned player,unsigned choice) {
    if(choice==2) { s.offscreen[player]=GunOffscreen::shoot; return; }
    if(s.offscreen[player]==GunOffscreen::shoot) s.offscreen[player]=GunOffscreen::off;   // the gun's own reload below the screen stays: it works beside both
    s.reload[player]=choice ? GunReload::button : GunReload::magazine;
}
inline uint16_t gun_reload_picture(const GunSettings& s,unsigned player) {
    switch(s.offscreen[player]) {
    case GunOffscreen::shoot: return kGunGlyphShootReload;
    case GunOffscreen::aim: return kGunGlyphAimReload;
    case GunOffscreen::off: break;
    }
    return s.reload[player]==GunReload::button ? kGunGlyphStrikeReload : kGunGlyphMagazineReload;
}
// Whose words the game's texts have when `player` holds a gun and reads them.
inline DeviceText gun_text(const GunSettings& s,unsigned player=0) {
    switch(s.offscreen[player]) {
    case GunOffscreen::shoot: return DeviceText::gun_shoot_off;
    case GunOffscreen::aim: return DeviceText::gun_aim_off;
    case GunOffscreen::off: break;
    }
    return s.reload[player]==GunReload::button ? DeviceText::gun_slap : DeviceText::gun;
}
}
