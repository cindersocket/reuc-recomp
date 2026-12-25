#pragma once
#include "input_prompts.h"
struct ImDrawList;
struct ImVec2;
namespace uc {
// The light gun's prompts: one pistol silhouette (muzzle to the left) with the part to use lit. Codes 0..5 are the gun's controls (PhysicalKind::gun_button: trigger,
// magazine release, front button, palm strike, hat press, rear button); 6 is kGunReload, 7 kGunBoth, and the codes after it exist for drawing only: the prompt code picks the
// one that matches the reload settings, or the direction of the 5-way hat.
constexpr uint16_t kGunGlyphMagazineReload=kGunReload;   // release, then palm strike
constexpr uint16_t kGunGlyphStrikeReload=8;              // palm strike alone
constexpr uint16_t kGunGlyphShootReload=9;               // shoot off the screen
constexpr uint16_t kGunGlyphAimReload=10;                 // aim off the bottom of the screen
constexpr uint16_t kGunGlyphHatLook=11;                  // the hat: any of its eight directions
constexpr uint16_t kGunGlyphHatUp=12,kGunGlyphHatDown=13,kGunGlyphHatLeft=14,kGunGlyphHatRight=15;
constexpr uint16_t kGunGlyphCount=16;
// The glyph is fitted into the box and centred; a code from kGunGlyphCount up draws nothing.
void draw_gun_glyph(ImDrawList&,ImVec2 position,ImVec2 size,uint16_t code,PromptStyle);
// The gun with arrows on both sides: its swing and shake gestures.
void draw_gun_motion_icon(ImDrawList&,ImVec2 position,ImVec2 size,PromptStyle);
float gun_glyph_aspect(uint16_t code);   // width / height; 1 for a code that draws nothing
float gun_motion_aspect();
}
