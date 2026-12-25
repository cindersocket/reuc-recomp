#include "tutorial_skip_screen.h"
#include "gun_glyphs.h"
#include "imgui.h"
#include "localization.h"
#include "pad_glyphs.h"
#include "prompt_icons.h"
#include <cfloat>
#include <cmath>
namespace uc {
bool TutorialSkipScreen::hit(float x,float y) { std::lock_guard lock(mutex_); return x>=box_[0] && y>=box_[1] && x<=box_[2] && y<=box_[3]; }
void TutorialSkipScreen::build() {
    State s; { std::lock_guard lock(mutex_); s=state_; }
    const auto& io=ImGui::GetIO(); auto& d=*ImGui::GetBackgroundDrawList();
    ImGui::SetMouseCursor(ImGuiMouseCursor_None);
    const float w=io.DisplaySize.x,h=io.DisplaySize.y,unit=h/720;
    ImFont* font=io.Fonts->Fonts.Size>1 ? io.Fonts->Fonts[1] : ImGui::GetFont();
    const bool gun=s.device.lightgun,pad=s.device.gamepad;
    const char* text=launcher::text(language_,gun ? "tutorial_skip_gun" : pad ? "tutorial_skip_pad" : "tutorial_skip_key").data();
    const float size=24*unit,icon_h=(gun ? 52 : 36)*unit,aspect=gun ? gun_glyph_aspect(kGunHold.code) : pad ? pad_glyph_aspect(kPadHold) : 1.f;
    const float icon_w=icon_h*aspect,gap=14*unit,pad_x=20*unit,pad_y=12*unit,margin=28*unit;
    const float text_w=font->CalcTextSizeA(size,FLT_MAX,0,text).x,height=icon_h+2*pad_y,width=icon_w+gap+text_w+2*pad_x;
    const ImVec2 from{std::round(w-margin-width),std::round(h-margin-height)},to{w-margin,h-margin};
    d.AddRectFilled(from,to,s.over ? IM_COL32(96,26,22,235) : IM_COL32(14,12,11,225),5*unit);
    d.AddRect(from,to,s.over ? IM_COL32(236,230,218,255) : IM_COL32(150,60,54,255),5*unit,0,1.5f*unit);
    const ImVec2 icon{from.x+pad_x,from.y+pad_y};
    if(gun)draw_gun_glyph(d,icon,{icon_w,icon_h},kGunHold.code,PromptStyle::sculpted);
    else if(pad)draw_pad_glyph(d,icon,{icon_w,icon_h},kPadHold,s.device.family);
    else {
        draw_keycap(d,icon,{icon_w,icon_h},PromptStyle::sculpted);
        const auto letter=font->CalcTextSizeA(size*.85f,FLT_MAX,0,"T");
        d.AddText(font,size*.85f,{icon.x+(icon_w-letter.x)/2,icon.y+(icon_h-letter.y)/2},IM_COL32_WHITE,"T");
    }
    d.AddText(font,size,{icon.x+icon_w+gap,from.y+(height-size)/2},IM_COL32(236,230,218,255),text);
    if(s.progress>0)d.AddRectFilled({from.x+4*unit,to.y-6*unit},{from.x+4*unit+(width-8*unit)*s.progress,to.y-3*unit},IM_COL32(222,58,46,255));
    std::lock_guard lock(mutex_); box_={from.x/w,from.y/h,to.x/w,to.y/h};
}
}
