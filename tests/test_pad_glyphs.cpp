#include "check.h"
#include "pad_glyphs.h"
#include "gun_glyphs.h"
#include "gun_pictures.h"
#include <cmath>
#include "imgui.h"
#include <functional>
using namespace uc;
// Draws one glyph on a background list and reports the vertices it made; the context is built the way the settings menu test builds one (no GPU).
struct Canvas {
    Canvas() {
        ImGui::CreateContext(); auto& io=ImGui::GetIO(); io.DisplaySize={640,480}; io.DeltaTime=1.f/60; io.IniFilename=nullptr;
        io.BackendFlags|=ImGuiBackendFlags_RendererHasTextures;
        ImGui::NewFrame();
    }
    ~Canvas() { ImGui::EndFrame(); ImGui::DestroyContext(); }
    ImDrawList& list() { return *ImGui::GetBackgroundDrawList(); }
};
static std::vector<ImU32> colors(ImDrawList& list,const std::function<void()>& draw) {
    const int first=list.VtxBuffer.Size; draw();
    std::vector<ImU32> result; for(int i=first;i<list.VtxBuffer.Size;++i) result.push_back(list.VtxBuffer[i].col);
    return result;
}
// The vertices one drawing made, position and colour, and whether all of them stay in the box (a pixel and a half of antialiasing and outline aside).
struct Drawn {
    std::vector<float> shape; bool inside=true;
    bool operator==(const Drawn& o) const { return shape==o.shape; }
};
static Drawn drawn(ImDrawList& list,ImVec2 at,ImVec2 size,const std::function<void()>& draw) {
    const int first=list.VtxBuffer.Size; draw();
    Drawn result;
    for(int i=first;i<list.VtxBuffer.Size;++i) {
        const auto& v=list.VtxBuffer[i];
        result.shape.insert(result.shape.end(),{v.pos.x,v.pos.y,float(v.col)});
        result.inside&=std::isfinite(v.pos.x) && std::isfinite(v.pos.y) && v.pos.x>=at.x-1.5f && v.pos.y>=at.y-1.5f && v.pos.x<=at.x+size.x+1.5f && v.pos.y<=at.y+size.y+1.5f;
    }
    return result;
}
// The light gun: every code in both styles draws something of its own inside its box, at text size and at prompt size.
static void test_gun_glyphs(ImDrawList& list) {
    for(float height:{24.f,128.f}) for(auto style:{PromptStyle::sculpted,PromptStyle::monochrome}) {
        std::vector<Drawn> seen;
        for(uint16_t code=0;code<=kGunGlyphCount;++code) {
            const bool motion=code==kGunGlyphCount;   // one past the codes: the gesture picture
            const float aspect=motion ? gun_motion_aspect() : gun_glyph_aspect(code);
            CHECK(aspect>=.8f && aspect<=3.2f);
            const ImVec2 at{100,100},size{height*aspect,height};
            const auto result=drawn(list,at,size,[&]{ if(motion) draw_gun_motion_icon(list,at,size,style); else draw_gun_glyph(list,at,size,code,style); });
            CHECK(!result.shape.empty() && result.inside);
            for(const auto& other:seen) CHECK(!(result==other));
            seen.push_back(result);
            for(const ImVec2 other:{ImVec2{size.x*1.5f,size.y},ImVec2{size.x,size.y*1.5f}})   // a box of another shape still holds it
                CHECK(drawn(list,at,other,[&]{ if(motion) draw_gun_motion_icon(list,at,other,style); else draw_gun_glyph(list,at,other,code,style); }).inside);
        }
    }
    for(uint16_t code=0;code<kGunGlyphCount;++code) {   // the shared entry points know the gun's inputs
        const PhysicalInput input{PhysicalKind::gun_button,code};
        CHECK(pad_glyph_aspect(input)==gun_glyph_aspect(code));
        CHECK(!colors(list,[&]{draw_pad_glyph(list,{10,10},{40*pad_glyph_aspect(input),40},input,PadFamily::xbox);}).empty());
    }
    for(uint16_t code:{uint16_t(kGunGlyphCount),uint16_t(1000),uint16_t(65535)}) {
        CHECK(gun_glyph_aspect(code)==1.f);
        CHECK(colors(list,[&]{draw_gun_glyph(list,{10,10},{40,40},code,PromptStyle::sculpted);}).empty());
    }
    CHECK(colors(list,[&]{draw_gun_glyph(list,{10,10},{0,0},0,PromptStyle::sculpted);}).empty());
}
// The instruction pictures: each stays in its box all through its loop, moves, and is not another one.
static void test_gun_pictures(ImDrawList& list) {
    const ImVec2 at{100,100},size{400,300};
    std::vector<Drawn> seen;
    for(const auto& picture:gun_pictures()) for(auto style:{PromptStyle::sculpted,PromptStyle::monochrome}) {
        const auto frame=[&](float phase) { return drawn(list,at,size,[&]{picture.draw(list,at,size,phase,style);}); };
        const auto start=frame(0);
        bool moves=false;
        for(int step=0;step<50;++step) {
            const auto now=frame(step/50.f);
            CHECK(!now.shape.empty() && now.inside);
            moves|=!(now==start);
        }
        CHECK(moves);
        CHECK(frame(1)==start && frame(-1)==start && frame(NAN)==start);   // one loop, and nothing odd for odd input
        for(const auto& other:seen) CHECK(!(start==other));
        seen.push_back(start);
    }
}
static bool any(const std::vector<ImU32>& list,const std::function<bool(int,int,int)>& match) {
    for(auto c:list) if((c>>24)>0 && match(int(c&255),int((c>>8)&255),int((c>>16)&255))) return true;
    return false;
}
static PhysicalInput button(uint16_t code) { return {PhysicalKind::pad_button,code}; }
static PhysicalInput axis(uint16_t code) { return {PhysicalKind::pad_axis,code}; }
int main() {
    Canvas canvas; auto& list=canvas.list(); const ImVec2 at{10,10},size{40,40};
    // Every input of the defaults, in every family, draws something and has a sensible shape.
    std::vector<PhysicalInput> inputs;
    for(uint16_t code:{0,1,2,3,4,6,7,8,9,10,11,12,13,14}) inputs.push_back(button(code));
    for(uint16_t code:{0,1,2,3,4,5,6,7,9,11}) inputs.push_back(axis(code));
    for(auto family:{PadFamily::xbox,PadFamily::playstation,PadFamily::nintendo,PadFamily::generic}) {
        for(auto input:inputs) {
            CHECK(pad_glyph_aspect(input)>=.8f && pad_glyph_aspect(input)<=2.5f);
            CHECK(!colors(list,[&]{draw_pad_glyph(list,at,{size.y*pad_glyph_aspect(input),size.y},input,family);}).empty());
        }
        CHECK(!colors(list,[&]{draw_gyro_icon(list,at,{size.y*gyro_icon_aspect(),size.y},family);}).empty());
    }
    // The look of each family, by its colours: Xbox buttons are dark with a green A, PlayStation has a blue cross, Nintendo's buttons are light.
    auto xbox_a=colors(list,[&]{draw_pad_glyph(list,at,size,button(0),PadFamily::xbox);});
    CHECK(any(xbox_a,[](int r,int g,int b){return g>r+40 && g>b+40;}));                             // the green A
    auto xbox_b=colors(list,[&]{draw_pad_glyph(list,at,size,button(1),PadFamily::xbox);});
    CHECK(any(xbox_b,[](int r,int g,int b){return r>g+60 && r>b+60;}));                             // the red B
    auto xbox_y=colors(list,[&]{draw_pad_glyph(list,at,size,button(3),PadFamily::xbox);});
    CHECK(any(xbox_y,[](int r,int g,int b){return r>180 && g>150 && b<90;}));                       // the yellow Y
    auto cross=colors(list,[&]{draw_pad_glyph(list,at,size,button(0),PadFamily::playstation);});
    CHECK(any(cross,[](int r,int g,int b){return b>r+60;}) && !any(cross,[](int r,int g,int b){return g>r+40 && g>b+40;}));   // the blue cross, no Xbox green
    auto circle=colors(list,[&]{draw_pad_glyph(list,at,size,button(1),PadFamily::playstation);});
    CHECK(any(circle,[](int r,int g,int b){return r>g+60 && r>b+40;}));                             // the red circle
    auto nintendo=colors(list,[&]{draw_pad_glyph(list,at,size,button(0),PadFamily::nintendo);});
    CHECK(any(nintendo,[](int r,int g,int b){return r>200 && g>200 && b>200;}));                     // light button faces
    // A held shoulder button or trigger is wider than tall; a face button is round.
    CHECK(pad_glyph_aspect(button(9))>1.3f && pad_glyph_aspect(axis(11))>1.3f && pad_glyph_aspect(button(0))==1.f);
    // The Wii Remote's buttons: each draws, in the remote's white (the A, the D-pad, + - 1 2 Home) or the nunchuk's dark grey (Z, C and the B trigger); round ones are round.
    for(uint16_t code=0;code<kWiiButtonCount;++code) {
        const PhysicalInput wii{PhysicalKind::wii_button,code};
        CHECK(pad_glyph_aspect(wii)>=.8f && pad_glyph_aspect(wii)<=2.5f);
        CHECK(!colors(list,[&]{draw_pad_glyph(list,at,{size.y*pad_glyph_aspect(wii),size.y},wii,PadFamily::xbox);}).empty());
    }
    const PhysicalInput wii_a{PhysicalKind::wii_button,8},wii_z{PhysicalKind::wii_button,11},wii_b{PhysicalKind::wii_button,7};
    CHECK(any(colors(list,[&]{draw_pad_glyph(list,at,size,wii_a,PadFamily::xbox);}),[](int r,int g,int b){return r>200 && g>200 && b>200;}));   // white plastic
    CHECK(pad_glyph_aspect(wii_z)>1.2f && pad_glyph_aspect(wii_b)>1.2f && pad_glyph_aspect(wii_a)==1.f);
    CHECK(colors(list,[&]{draw_pad_glyph(list,at,size,wii_a,PadFamily::nintendo);}).size()==colors(list,[&]{draw_pad_glyph(list,at,size,wii_a,PadFamily::playstation);}).size());   // the family of a gamepad does not change the remote
    CHECK(!colors(list,[&]{draw_wii_motion_icon(list,at,{size.y*gyro_icon_aspect(),size.y});}).empty());
    test_gun_glyphs(list);
    test_gun_pictures(list);
    // Nothing the prompt does not know is drawn: a key is not a gamepad input.
    CHECK(colors(list,[&]{draw_pad_glyph(list,at,size,{PhysicalKind::key,4},PadFamily::xbox);}).empty());
}
