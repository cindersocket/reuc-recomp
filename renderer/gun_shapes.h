#pragma once
#include "input_prompts.h"
#include "imgui.h"
#include <cmath>
#include <initializer_list>
// The drawing parts shared by the light gun's icons (gun_glyphs.cpp) and instruction pictures (gun_pictures.cpp).
namespace uc::gun_draw {
constexpr float kPi=3.14159265f;
// Where the controls are on the RS3 Reaper's left side, measured on a photo of it: two buttons at the front (a little further apart here than there, so that both show at text size),
// the hat above and behind them, the trigger in its guard, the magazine release at the top of the grip.
constexpr ImVec2 kAtTrigger={.93f,.46f},kAtFront={.135f,.40f},kAtRear={.310f,.40f},kAtHat={.555f,.285f},kAtRelease={1.109f,.50f};
constexpr float kGunWidth=1.47f;   // the silhouette's box in its own units; its height is 1
constexpr float kGrip=.175f;       // how far back the grip is; the hands and the magazine hang on it
struct Look {ImU32 body,lit,idle,seam,line,arrow;float stroke;ImU32 button;};
Look look(PromptStyle);
// Local units to the screen: scale, turn (clockwise on screen), move.
struct Frame {
    ImVec2 origin;float unit,cosine=1,sine=0;
    ImVec2 at(float x,float y) const {return {origin.x+(x*cosine-y*sine)*unit,origin.y+(x*sine+y*cosine)*unit};}
    Frame shifted(float x,float y,float scale=1) const {Frame result=*this;result.origin=at(x,y);result.unit*=scale;return result;}
    // A gun whose middle stands at (x,y) of this frame, turned by angle.
    Frame placed(float x,float y,float scale,float angle) const {
        Frame result{at(x,y),unit*scale,std::cos(angle),std::sin(angle)};
        result.origin=result.at(-kGunWidth/2,-.5f);return result;
    }
};
void shape(ImDrawList&,const Frame&,std::initializer_list<ImVec2>,ImU32 fill,ImU32 edge=0,float width=0);
void stroke(ImDrawList&,const Frame&,std::initializer_list<ImVec2>,ImU32 color,float width);
void dot(ImDrawList&,const Frame&,float x,float y,float r,ImU32 color);
void arrow(ImDrawList&,const Frame&,ImVec2 tail,ImVec2 tip,float width,const Look&);
// The pistol, muzzle at x=0. lit: a bit per control (1<<0 the trigger .. 1<<5 the rear button); magazine: how far it hangs out of the grip; below 0: there is none.
void gun(ImDrawList&,const Frame&,const Look&,unsigned lit,float magazine=0);
// People: white with a dark outline and a few creases, all in the gun's units, so that they hang on the gun's parts.
enum class Thumb:uint8_t {rest,release};   // along the frame, or its tip on the magazine release
void grip_hand_back(ImDrawList&,const Frame& gun,const Look&,float cuff=1);    // the shooting hand's wrist and sleeve: before the gun
void grip_hand_front(ImDrawList&,const Frame& gun,const Look&,Thumb,float press=0);   // its fingers round the grip and its thumb: after the gun. press: 0..1, the finger on the trigger
void striking_hand(ImDrawList&,const Frame& gun,const Look&,float x,float y);   // the other hand, its heel up at (kGrip+x,y), the fingers bent back out of the way
void curve(ImDrawList&,const Frame&,std::initializer_list<ImVec2>,ImU32 fill,ImU32 edge,float width);   // a smooth closed outline through the points
void crease(ImDrawList&,const Frame&,std::initializer_list<ImVec2>,ImU32 color,float width);            // a smooth open line
void struck_gun(ImDrawList&,const Frame&,const Look&);   // smaller, with an arrow up into the magazine
void cycle(ImDrawList&,const Frame&,float x,float y,float r,const Look&);   // two thirds of a turn with a head: "reload"
void hat(ImDrawList&,const Frame&,float x,float y,const Look&,unsigned lit,bool pressed);   // radius .5
void screen(ImDrawList&,const Frame&,float x0,float y0,float x1,float y1,const Look&);
void flash(ImDrawList&,const Frame&,float x,float y,const Look&);   // radius .22
void to_and_fro(ImDrawList&,const Frame&,float cx,float cy,float radius,float middle,ImU32 color);
Frame fit(ImVec2 position,ImVec2 size,float aspect);   // the box's largest centred area of this aspect, in units of its height
}
