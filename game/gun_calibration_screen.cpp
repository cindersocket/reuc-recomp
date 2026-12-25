#include "gun_calibration_screen.h"
#include "gun_glyphs.h"
#include "imgui.h"
#include "localization.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
namespace uc {
namespace {
constexpr ImU32 kWhite=IM_COL32(236,230,218,255),kQuiet=IM_COL32(170,164,154,255),kShadow=IM_COL32(0,0,0,200),kGood=IM_COL32(140,210,130,255),kBad=IM_COL32(255,135,120,255);
constexpr ImU32 kPlayer[kGunPlayers]={IM_COL32(222,58,46,255),IM_COL32(74,140,255,255)};   // as the game's own sights
constexpr ImU32 kPaper=IM_COL32(12,11,10,255);
// Text in the middle, broken into lines; returns where it ends.
float centred(ImDrawList& d,ImFont* font,float size,float x,float y,float width,ImU32 colour,const char* text) {
    const char* end=text+std::char_traits<char>::length(text);
    while(text<end) {
        const char* stop=font->CalcWordWrapPosition(size,text,end,width);
        if(stop==text) ++stop;
        const float w=font->CalcTextSizeA(size,FLT_MAX,0,text,stop).x;
        d.AddText(font,size,{std::round(x-w/2)+1,y+1},kShadow,text,stop); d.AddText(font,size,{std::round(x-w/2),y},colour,text,stop);
        y+=size*1.3f; text=stop;
        while(text<end && *text==' ') ++text;
    }
    return y;
}
}
const char* GunCalibrationScreen::tr(std::string_view key) const { return launcher::text(language_,key).data(); }
bool GunCalibrationScreen::has_room(const GunScreen& s) {
    for(const auto& t:kGunTargets) {
        const float x=s.display_x+t[0]*s.display_w-s.window_x,y=s.display_y+t[1]*s.display_h-s.window_y;
        if(x<s.window_w*.03f || x>s.window_w*.97f || y<s.window_h*.03f || y>s.window_h*.97f) return false;
    }
    return true;
}
void GunCalibrationScreen::build() {
    State s; { std::lock_guard lock(mutex_); s=state_; }
    const auto& io=ImGui::GetIO(); auto& d=*ImGui::GetBackgroundDrawList();
    ImGui::SetMouseCursor(ImGuiMouseCursor_None);
    const float w=io.DisplaySize.x,h=io.DisplaySize.y,unit=h/720;
    ImFont* sans=ImGui::GetFont(); ImFont* serif=io.Fonts->Fonts.Size>1 ? io.Fonts->Fonts[1] : sans;
    const auto& c=s.calibration; const auto& v=c.view;
    if(v.stage==GunCalibrationStage::idle) {
        if(!c.offered) return;
        const char* text=tr("gun_cal_hold");
        const float size=19*unit,icon_h=34*unit,icon_w=icon_h*gun_glyph_aspect(uint16_t(GunButton::front)),gap=8*unit,margin=20*unit;
        const float text_w=serif->CalcTextSizeA(size,FLT_MAX,0,text).x,total=icon_w+gap+text_w,x=w-margin-total,y=h-margin-icon_h;
        d.AddRectFilled({x-10*unit,y-6*unit},{w-margin+10*unit,h-margin+10*unit},IM_COL32(0,0,0,150),4*unit);
        draw_gun_glyph(d,{x,y},{icon_w,icon_h},uint16_t(GunButton::front),PromptStyle::sculpted);
        d.AddText(serif,size,{x+icon_w+gap,y+(icon_h-size)/2},kWhite,text);
        const float bar=h-margin+4*unit;
        d.AddRectFilled({x,bar},{x+total,bar+3*unit},IM_COL32(255,255,255,45));
        if(c.hold>0) d.AddRectFilled({x,bar},{x+total*c.hold,bar+3*unit},kPlayer[0]);
        return;
    }
    d.AddRectFilled({0,0},{w,h},kPaper);
    const float scale_x=w/float(std::max(1u,s.screen.pixels_w)),scale_y=h/float(std::max(1u,s.screen.pixels_h));
    const auto at=[&](float x,float y) { const auto p=gun_window_pixel(s.screen,x,y); return ImVec2{p[0]*scale_x,p[1]*scale_y}; };
    const float middle=w/2,wide=std::min(w*.6f,820*unit),lower=h*.66f;
    const ImU32 colour=kPlayer[v.player]; const char* name=tr(v.player ? "gun_player_2" : "gun_player_1");
    const auto heading=[&](const char* text,ImU32 of) { return centred(d,serif,38*unit,middle,h*.2f,wide,of,text); };
    const auto footer=[&](const char* text) { centred(d,sans,20*unit,middle,h*.91f,w*.9f,kQuiet,text); };
    switch(v.stage) {
    case GunCalibrationStage::ready: {
        heading(name,colour);
        const float icon=150*unit; draw_gun_glyph(d,{middle-icon,h*.38f},{icon*2,icon},uint16_t(GunButton::trigger),PromptStyle::sculpted);
        centred(d,serif,24*unit,middle,lower,wide,kWhite,tr("gun_cal_ready"));
        footer(tr("gun_cal_skip")); break;
    }
    case GunCalibrationStage::opening: heading(name,colour); centred(d,serif,24*unit,middle,lower,wide,kWhite,tr("gun_cal_opening")); break;
    case GunCalibrationStage::aim: {
        heading(name,colour);
        const auto& t=kGunTargets[std::min<size_t>(v.target,kGunTargets.size()-1)]; const ImVec2 p=at(t[0],t[1]);
        for(const float r:{44.f,28.f,12.f}) d.AddCircle(p,r*unit,colour,64,3*unit);
        d.AddLine({p.x-58*unit,p.y},{p.x+58*unit,p.y},kWhite,1.5f*unit); d.AddLine({p.x,p.y-58*unit},{p.x,p.y+58*unit},kWhite,1.5f*unit);
        d.AddCircleFilled(p,4*unit,kWhite);
        const float y=centred(d,serif,24*unit,middle,lower,wide,kWhite,tr("gun_cal_shoot"));
        const auto count=std::to_string(v.target+1)+" / "+std::to_string(kGunTargets.size())+"     "+std::to_string(v.seconds)+" s";
        centred(d,serif,24*unit,middle,y+10*unit,wide,v.seconds<=10 ? kBad : kQuiet,count.c_str());
        footer(tr("gun_cal_cancel")); break;
    }
    case GunCalibrationStage::saving: heading(name,colour); centred(d,serif,24*unit,middle,lower,wide,kWhite,tr("gun_cal_saving")); break;
    case GunCalibrationStage::no_room: heading(tr("gun_cal_title"),kWhite); centred(d,serif,24*unit,middle,h*.45f,wide,kWhite,tr("gun_cal_no_room")); footer(tr("gun_cal_done")); break;
    case GunCalibrationStage::check: {
        float y=heading(tr("gun_cal_title"),kWhite)+20*unit; bool saved=false;
        for(unsigned n=0;n<kGunPlayers;++n) if(v.results[n]!=GunCalibrationResult::none) {
            const char* key=""; switch(v.results[n]) {
                case GunCalibrationResult::none: break;
                case GunCalibrationResult::saved: key="gun_cal_saved"; saved=true; break;
                case GunCalibrationResult::skipped: key="gun_cal_skipped"; break;
                case GunCalibrationResult::timed_out: key="gun_cal_timed_out"; break;
                case GunCalibrationResult::unplugged: key="gun_cal_unplugged"; break;
                case GunCalibrationResult::failed: key="gun_cal_failed"; break;
            }
            y=centred(d,serif,24*unit,middle,y,wide,v.results[n]==GunCalibrationResult::saved ? kGood : v.results[n]==GunCalibrationResult::skipped ? kQuiet : kBad,
                      (std::string(tr(n ? "gun_player_2" : "gun_player_1"))+": "+tr(key)).c_str());
        }
        if(saved) centred(d,serif,24*unit,middle,lower,wide,kWhite,tr("gun_cal_check"));
        for(unsigned n=0;n<kGunPlayers;++n) if(c.aimed[n]) {
            const auto p=at(c.aim[n][0],c.aim[n][1]);
            d.AddCircle(p,20*unit,kPlayer[n],48,3*unit); d.AddCircleFilled(p,3*unit,kPlayer[n]);
            for(const auto [x,y2]:{std::pair{1.f,0.f},{-1.f,0.f},{0.f,1.f},{0.f,-1.f}}) d.AddLine({p.x+x*14*unit,p.y+y2*14*unit},{p.x+x*30*unit,p.y+y2*30*unit},kPlayer[n],3*unit);
        }
        footer(tr("gun_cal_done")); break;
    }
    case GunCalibrationStage::idle: break;
    }
}
}
