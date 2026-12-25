#pragma once
#include "input_prompts.h"
#include <span>
struct ImDrawList;
struct ImVec2;
namespace uc {
// The light gun's instruction pictures, in place of the Wii Remote and Nunchuk drawings: the icons' gun (gun_glyphs.h), moving, without words.
// Each is fitted as a kGunPictureAspect panel into the box and centred; phase runs 0..1 over one loop of the movement (other values wrap).
constexpr float kGunPictureAspect=4.f/3;
using GunPictureDraw=void(ImDrawList&,ImVec2 position,ImVec2 size,float phase,PromptStyle);
GunPictureDraw draw_gun_aim_shoot,
    draw_gun_reload_magazine,        // release, then palm strike
    draw_gun_reload_button,          // palm strike alone
    draw_gun_reload_shoot_off,       // a shot off the screen
    draw_gun_reload_aim_off,         // aim below the screen
    draw_gun_look,                   // the hat's eight directions
    draw_gun_next_weapon,            // press the hat
    draw_gun_action,                 // rear button: pick up
    draw_gun_knife,                  // hold the rear button and sweep the gun
    draw_gun_grenade,                // hold the rear button and pull the trigger
    draw_gun_shake,                  // counter: palm strikes or a fast sweep
    draw_gun_pause,                  // front button: pause, the second player joins
    draw_gun_two_players;
// The same movements small, on nothing, for the running game: under its own "reload" word when a gun is empty. One loop lasts kGunHintSeconds, in the rhythm of the game's shake prompt.
enum class GunReloadHint:uint8_t {release,strike,shoot_off,aim_off};
constexpr float kGunHintAspect=1.25f,kGunHintSeconds=.8f;
void draw_gun_reload_hint(ImDrawList&,ImVec2 position,ImVec2 size,GunReloadHint,float phase,PromptStyle);
struct GunPicture {const char* name;GunPictureDraw* draw;};
std::span<const GunPicture> gun_pictures();   // all of the above, in that order
}
