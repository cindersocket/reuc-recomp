#include "prompt_picture.h"
#include "prompt_icons.h"
#include "pad_glyphs.h"
#include "gun_glyphs.h"
#include "gun_pictures.h"
#include "wide_view.h"
#ifdef _WIN32
#include <intrin.h> // Load Clang's intrinsic guards before SDL 3.2.0's compatibility definitions.
#endif
#include <SDL3/SDL.h>
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <climits>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
namespace uc {
namespace {
struct Token {std::string label;std::optional<PhysicalInput> input;bool cap=false;bool both_directions=false;bool gyro=false;bool column=false;};   // column: starts at the list's second column   // gyro: the gamepad's motion icon (the gesture of a shake or swing)
bool pad_token(const Token& token) {return token.input && (token.input->kind==PhysicalKind::pad_button || token.input->kind==PhysicalKind::pad_axis || token.input->kind==PhysicalKind::wii_button || token.input->kind==PhysicalKind::gun_button);}
bool gun_token(const Token& token) {return token.input && token.input->kind==PhysicalKind::gun_button;}
std::string physical_name(PhysicalInput input) {
    if(input.kind==PhysicalKind::mouse) {
        if(input.code==1)return "ЛКМ";
        if(input.code==3)return "ПКМ";
        if(input.code==2)return "Колесо";
        return "Мышь "+std::to_string(input.code);
    }
    if(input.kind==PhysicalKind::wheel)return input.code==1 ? "Колесо вверх" : "Колесо вниз";
    if(input.code>=79 && input.code<=82)return std::array{"\u2192","\u2190","\u2193","\u2191"}[input.code-79];   // the arrow keys
    const char* name=SDL_GetScancodeName(SDL_Scancode(input.code));
    return name && *name ? name : "Клавиша "+std::to_string(input.code);
}
// Compact: inline text glyph cell; mouse/wheel are icon-only and alternatives share one row.
std::vector<std::vector<Token>> tokens(const PromptDescription& description,bool compact) {
    std::vector<std::vector<Token>> rows;
    if(!description.lines.empty()) {
        for(const auto& line:description.lines) {
            auto& row=rows.emplace_back();
            if(line.device_picture) {
                if(description.device.gamepad)row.push_back({"",{},true,false,true});
                else row.push_back({"",description.device.lightgun ? PhysicalInput{PhysicalKind::gun_button,0} : PhysicalInput{PhysicalKind::mouse,0},true});
            }
            for(const auto& input:line.inputs)row.push_back({input.kind==PhysicalKind::key ? physical_name(input) : "",input,true});
            if(line.sweep)row.push_back({"",{},true,false,true});
            if(!line.label.empty()) {row.push_back({line.label,{},false});row.back().column=true;}
        }
        return rows;
    }
    if(description.alternatives.empty())return {{{compact ? "—" : "Не назначено",{},false}}};
    // Only the first assigned input of an action is shown: no "or" rows, no alternative bindings. Mouse and wheel are an icon without a caption.
    for(const auto& alternative:description.alternatives) {
        if(compact && !rows.empty())rows.back().push_back({"/",{},false});   // only the weapon pair (wheel up / wheel down) reaches this
        else if(!rows.empty())break;
        auto& row=compact && !rows.empty() ? rows.back() : rows.emplace_back();
        for(const auto& choice:alternative.choices) {
            if(!row.empty() && row.back().label!="/")row.push_back({"+",{},false});
            for(size_t i=0;i<choice.bindings.size() && (i==0 || compact);++i) {
                if(i)row.push_back({"/",{},false});
                const auto& binding=choice.bindings[i];
                for(const auto& modifier:binding.modifiers) {
                    row.push_back({modifier.kind!=PhysicalKind::key ? "" : physical_name(modifier),modifier,true});row.push_back({"+",{},false});
                }
                const bool icon=binding.input.kind!=PhysicalKind::key;
                row.push_back({icon ? "" : physical_name(binding.input),binding.input,true});
            }
        }
        if(alternative.gesture) {   // a mouse picture (a gamepad, the remote or the light gun with arrows for those) stands in for the Wii Remote of the shake/swing prompts and moves with its pane
            if(!row.empty() && row.back().label!="/")row.push_back({"+",{},false});
            if(description.device.gamepad || description.device.wiimote || description.device.lightgun)row.push_back({"",{},true,false,true});
            else row.push_back({"",PhysicalInput{PhysicalKind::mouse,0},true});
        }
    }
    // "Control Pad up/down" bound to wheel up and wheel down reads as one two-way wheel icon.
    if(compact && rows.size()==1 && rows[0].size()==3 && rows[0][1].label=="/") {
        const auto& a=rows[0][0];const auto& b=rows[0][2];
        if(a.input && b.input && a.input->kind==PhysicalKind::wheel && b.input->kind==PhysicalKind::wheel && a.input->code!=b.input->code) {
            auto merged=a;merged.both_directions=true;rows[0]={merged};
        }
    }
    return rows;
}
float length(ImVec2 a,ImVec2 b) {return std::hypot(a.x-b.x,a.y-b.y);}
// The light gun's reload below the game's "reload": it moves and pulses with the word, but never fades away with it. Above the word where it would reach the subtitles.
void gun_hint(ImDrawList& list,const std::array<ImVec2,4>& corners,float alpha,GunReloadHint hint,RenderExtent extent,PromptStyle style) {
    float x0=corners[0].x,x1=x0,y0=corners[0].y,y1=y0;
    for(const auto& c:corners) {x0=std::min(x0,c.x);x1=std::max(x1,c.x);y0=std::min(y0,c.y);y1=std::max(y1,c.y);}
    const float word=y1-y0,height=word*.72f,width=height*kGunHintAspect;
    if(height<4)return;
    float top=y1-word*.06f;
    if(top+height>extent.height*.78f)top=y0+word*.12f-height;
    const float left=std::clamp((x0+x1-width)/2,0.f,std::max(0.f,extent.width-width));
    const int first=list.VtxBuffer.Size;
    const uint64_t loop=uint64_t(kGunHintSeconds*1000);
    list.PushClipRectFullScreen();
    draw_gun_reload_hint(list,{left,top},{width,height},hint,float(SDL_GetTicks()%loop)/loop,style);
    list.PopClipRect();
    const float shown=.6f+.4f*std::clamp(alpha,0.f,1.f);
    for(int i=first;i<list.VtxBuffer.Size;++i) {auto& c=list.VtxBuffer[i].col;c=(c&0x00FFFFFFu)|(ImU32((c>>24)*shown)<<24);}
}
void picture(ImDrawList& list,const gx::PromptDraw& prompt,RenderExtent extent,const std::array<uint32_t,4>& source,PromptStyle style) {
    const auto place_x=[&](float x){return (x-source[0])*extent.width/source[2];};
    const auto place_y=[&](float y){return (y-source[1])*extent.height/source[3];};
    std::array<ImVec2,4> corners;
    for(size_t i=0;i<4;++i)corners[i]={place_x(prompt.efb_corners[i*2]),place_y(prompt.efb_corners[i*2+1])};
    // Native ultrawide: the prompts' corners were narrowed with the text line they stand in when the packet was sealed (renderer/ultrawide.h).
    const float width=length(corners[0],corners[1]),height=length(corners[0],corners[3]);
    if(width<1 || height<1)return;
    if(prompt.description.gun_hint) {gun_hint(list,corners,prompt.alpha[0],GunReloadHint(*prompt.description.gun_hint),extent,style);return;}
    const auto rows=tokens(prompt.description,prompt.compact);
    if(prompt.compact && rows.size()==1 && rows[0].size()==1 && gun_token(rows[0][0])) {   // a gun in a line of text is larger than the letter it stands for, into the spaces beside it: its buttons are small
        const uint16_t code=rows[0][0].input->code;
        const float aspect=gun_glyph_aspect(code),w=std::min(width*(aspect>2 ? 2.7f : 2.f),extent.height*(aspect>2 ? .16f : .11f)),h=w/aspect;
        const ImVec2 middle{(corners[0].x+corners[2].x)/2,(corners[0].y+corners[2].y)/2};
        const float left=std::clamp(place_x(prompt.clip[0]),0.f,float(extent.width)),top=std::clamp(place_y(prompt.clip[1]),0.f,float(extent.height));
        list.PushClipRect({left,top},{std::clamp(place_x(prompt.clip[2]),left,float(extent.width)),std::clamp(place_y(prompt.clip[3]),top,float(extent.height))},false);
        const int first=list.VtxBuffer.Size;
        draw_gun_glyph(list,{middle.x-w/2,middle.y-h/2},{w,h},code,style);
        const float alpha=std::clamp((prompt.alpha[0]+prompt.alpha[1]+prompt.alpha[2]+prompt.alpha[3])/4,0.f,1.f);
        for(int i=first;i<list.VtxBuffer.Size;++i) {auto& c=list.VtxBuffer[i].col;c=(c&0x00FFFFFFu)|(ImU32(float(c>>24)*alpha)<<24);}
        list.PopClipRect();
        return;
    }
    const float pad=prompt.compact ? 1 : 4;
    auto* font=ImGui::GetFont();
    const float density=float(extent.height)/720;
    float font_size=height*.6f;   // icons fill the pane of the original picture; the fit loop below shrinks wide combinations
    const PadFamily family=prompt.description.device.family;
    auto has_icon=[](const Token& token){return token.cap && !token.gyro && !pad_token(token) && (!token.input || token.input->kind!=PhysicalKind::key);};
    auto mouse=[](const Token& token){return token.input && token.input->kind!=PhysicalKind::key && !pad_token(token);};
    auto token_width=[&](const Token& token) {
        if(gun_token(token))return gun_glyph_aspect(token.input->code)*font_size*1.35f;   // as tall as the mouse: the lit part must be found
        if(token.gyro && prompt.description.device.lightgun)return gun_motion_aspect()*font_size*1.35f;
        if(pad_token(token))return pad_glyph_aspect(*token.input)*font_size*1.2f;   // gamepad inputs are drawn in the look of the controller, not as keys
        if(token.gyro)return gyro_icon_aspect()*font_size*1.2f;
        const float label=font->CalcTextSizeA(font_size,FLT_MAX,0,token.label.c_str()).x;
        if(mouse(token))return label+font_size*.85f;
        return label+(token.cap ? font_size*.8f : 0)+(has_icon(token) ? font_size : 0);
    };
    float used_width=0;
    auto column=[&] {   // where a list's labels start: right of its widest picture
        float result=0;
        for(const auto& row:rows) {
            float x=pad;for(const auto& token:row) {if(token.column)break;x+=token_width(token)+font_size*.25f;}
            result=std::max(result,x);
        }
        return result+font_size*.35f;
    };
    auto layout=[&](bool draw) {
        used_width=0;
        const float second=column();
        float x=pad,y=pad;
        for(const auto& row:rows) {
            for(const auto& token:row) {
                const float w=token_width(token),h=font_size*1.55f;
                if(token.column)x=second;
                if(!prompt.compact && !token.column && x>pad && x+w>width-pad) {x=pad;y+=h;}
                if(draw && gun_token(token)) draw_gun_glyph(list,{x,y+font_size*.1f},{w,font_size*1.35f},token.input->code,style);
                else if(draw && pad_token(token)) draw_pad_glyph(list,{x,y+font_size*.2f},{w,font_size*1.2f},*token.input,family);
                else if(draw && token.gyro) {
                    if(prompt.description.device.lightgun) draw_gun_motion_icon(list,{x,y+font_size*.1f},{w,font_size*1.35f},style);
                    else if(prompt.description.device.wiimote) draw_wii_motion_icon(list,{x,y+font_size*.2f},{w,font_size*1.2f});
                    else draw_gyro_icon(list,{x,y+font_size*.2f},{w,font_size*1.2f},family);
                }
                else if(draw) {
                    if(token.cap && !mouse(token))draw_keycap(list,{x,y},{w,h},style);
                    float text_x=x+(token.cap && !mouse(token) ? font_size*.4f : 0);
                    if(mouse(token)) {
                        const bool wheel=token.input->kind==PhysicalKind::wheel;
                        draw_mouse_icon(list,{x,y+font_size*(wheel ? .2f : .1f)},{font_size*.85f,font_size*(wheel ? 1.15f : 1.35f)},*token.input,token.both_directions,style);
                        text_x+=font_size*1.1f;
                    } else if(has_icon(token)) {
                        const ImVec2 points[]={{text_x,y+font_size},{text_x+font_size*.25f,y+font_size*.35f},{text_x+font_size*.5f,y+font_size},{text_x+font_size*.75f,y+font_size*.35f}};
                        list.AddPolyline(points,4,IM_COL32(90,190,255,255),2*density,0);text_x+=font_size;
                    }
                    list.AddText(font,font_size,{text_x,y+font_size*.25f},IM_COL32_WHITE,token.label.c_str());
                }
                x+=w+font_size*.25f;
                used_width=std::max(used_width,x);
            }
            x=pad;y+=font_size*1.55f;
        }
        return y;
    };
    for(int attempt=0;attempt<8;++attempt) {
        float widest=0;for(const auto& row:rows)for(const auto& token:row)widest=std::max(widest,token_width(token)+(token.column ? column() : 0));
        const float ratio=std::max(layout(false)/std::max(1.f,height-pad),widest/std::max(1.f,width-2*pad));
        if(ratio<=1)break;
        font_size/=ratio*1.02f;
    }
    const float left=std::clamp(place_x(prompt.clip[0]),0.f,float(extent.width));
    const float top=std::clamp(place_y(prompt.clip[1]),0.f,float(extent.height));
    const float right=std::clamp(place_x(prompt.clip[2]),left,float(extent.width));
    const float bottom=std::clamp(place_y(prompt.clip[3]),top,float(extent.height));
    // ImGui clips text on the CPU before its vertices receive the pane transform.
    list.PushClipRect({-1,-1},{width+1,height+1},false);
    const int first_command=list.CmdBuffer.Size-1;
    const int first=list.VtxBuffer.Size;
    const float content_height=layout(false);
    float offset_x=(width-used_width)/2;
    const float offset_y=(height-content_height)/2;
    if(rows.size()==1 && rows[0].size()==1 && mouse(rows[0][0]) &&
       corners[0].y==corners[1].y && corners[0].x==corners[3].x && corners[1].x>corners[0].x && corners[3].y>corners[0].y) {
        // A pixel-aligned mouse center keeps mirrored button coverage equal at HUD sizes.
        const float center=corners[0].x+pad+font_size*.425f+offset_x;
        offset_x+=std::round(center)-center;
    }
    layout(true);
    for(int i=first;i<list.VtxBuffer.Size;++i) {
        auto& v=list.VtxBuffer[i];const float u=(v.pos.x+offset_x)/width,t=(v.pos.y+offset_y)/height;
        v.pos={corners[0].x*(1-u)*(1-t)+corners[1].x*u*(1-t)+corners[2].x*u*t+corners[3].x*(1-u)*t,
               corners[0].y*(1-u)*(1-t)+corners[1].y*u*(1-t)+corners[2].y*u*t+corners[3].y*(1-u)*t};
        const float alpha=prompt.alpha[0]*(1-u)*(1-t)+prompt.alpha[1]*u*(1-t)+prompt.alpha[2]*u*t+prompt.alpha[3]*(1-u)*t;
        ImU32 color=uint32_t(std::clamp(float(v.col>>24)*alpha,0.f,255.f))<<24;
        for(size_t lane=0;lane<3;++lane) {
            const float tint=prompt.tint[0][lane]*(1-u)*(1-t)+prompt.tint[1][lane]*u*(1-t)+prompt.tint[2][lane]*u*t+prompt.tint[3][lane]*(1-u)*t;
            color|=uint32_t(std::clamp(float((v.col>>(lane*8))&255)*tint,0.f,255.f))<<(lane*8);
        }
        v.col=color;
    }
    for(int i=first_command;i<list.CmdBuffer.Size;++i)list.CmdBuffer[i].ClipRect={left,top,right,bottom};
    list.PopClipRect();
}
}
void load_prompt_font(std::vector<char>& font_bytes) {
#ifdef _WIN32
        wchar_t directory[32768];const auto size=GetWindowsDirectoryW(directory,32768);
        if(!size || size>=32768)throw std::runtime_error("Windows fonts directory unavailable");
        std::ifstream file(std::filesystem::path(std::wstring(directory,size))/"Fonts"/"segoeuib.ttf",std::ios::binary);
        font_bytes.assign(std::istreambuf_iterator<char>(file),{});
        if(font_bytes.empty() || font_bytes.size()>INT_MAX)throw std::runtime_error("Segoe UI font unavailable");
#else
#if defined(__APPLE__)
        for(const char* path:{"/System/Library/Fonts/Supplemental/Arial Bold.ttf"}) {
#elif defined(__ANDROID__)
        for(const char* path:{"/system/fonts/RobotoStatic-Bold.ttf","/system/fonts/Roboto-Bold.ttf","/system/fonts/RobotoStatic-Regular.ttf","/system/fonts/Roboto-Regular.ttf"}) {
#else
        for(const char* path:{"/usr/share/fonts/TTF/DejaVuSans-Bold.ttf","/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"}) {   // SteamOS, Debian
#endif
            std::ifstream file(path,std::ios::binary);
            font_bytes.assign(std::istreambuf_iterator<char>(file),{});
            if(!font_bytes.empty())break;
        }
        if(font_bytes.empty() || font_bytes.size()>INT_MAX)throw std::runtime_error("DejaVu Sans Bold font unavailable");
#endif
        ImFontConfig font_config;font_config.FontDataOwnedByAtlas=false;
        if(!ImGui::GetIO().Fonts->AddFontFromMemoryTTF(font_bytes.data(),int(font_bytes.size()),20,&font_config))throw std::runtime_error("native prompt font initialization failed");
}
void draw_prompt_picture(const gx::PromptDraw& prompt,RenderExtent extent,const std::array<uint32_t,4>& source,PromptStyle style) {
    if(prompt.description.hidden)return;
    if(!source[2] || !source[3])throw std::invalid_argument("invalid native prompt display source");
    picture(*ImGui::GetBackgroundDrawList(),prompt,extent,source,style);
}
}
