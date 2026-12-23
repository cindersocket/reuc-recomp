#pragma once
// PS Vita: draws frame packets with vitaGL, with the programs of tev_cg.h. A first version that aims at the right picture, not at speed: it builds a vertex buffer for every
// draw and keeps textures as RGBA. Not drawn: indirect texturing, texture matrix indices by vertex, prompts. The game's glow is left out as in the desktop renderer.
#include "gx_packets.h"
#include "tev_cg.h"
#include <vitaGL.h>
#include <map>
#include <string>

namespace uc {
class VitaGl {
public:
    struct Stats { uint32_t draws=0,skipped=0,programs=0,failed=0,textures=0,copies=0,lost_copies=0,alpha_passes=0,errors=0; };
    using Say=void(*)(const char* format,...);
    void initialize(int width,int height,Say say);   // the size of the frame buffer that stands for GX's 640x480; vitaGL is running
    void render(const gx::FramePacket& packet);   // the draws and the picture copy
    void finish(const gx::FramePacket& packet) { if(packet.clear_after_copy) clear(packet,packet.texture_copy ? packet.texture_copy->source : packet.display_source); }   // the clear that ends a packet, after show()
    void release_unused();   // the textures and copies that only this renderer still holds; once a frame
    void show(int width,int height,const std::array<uint32_t,4>& source);   // the picture of the frame buffer on the display, without the swap
    bool separate_draws=false;   // a scene for each draw, for Vita3K: there draws of one scene lose data (another set in every run). Not seen on a console yet: compare both ways first.
    const Stats& stats() const { return stats_; }
private:
    struct Target { GLuint texture=0,frame=0; int width=0,height=0; };
    struct Program { GLuint id=0; std::map<std::string,GLint> at; };
    Target target(int width,int height,bool depth);
    Program* program(const std::string& vertex,const std::string& fragment);
    GLuint texture(const std::shared_ptr<const gx::TexturePixels>& pixels);
    void draw(const gx::DrawPacket& draw);
    void quad(GLuint from,const Target& to,const std::array<float,4>& part,int kind,bool flip);
    void clear(const gx::FramePacket& packet,const std::array<uint32_t,4>& region);
    std::array<int,4> pixels(const std::array<uint32_t,4>& region) const;
    Target efb_; Program* copies_[3]{}; GLuint blank_=0; std::map<std::pair<std::string,std::string>,Program> programs_; struct Copy { Target target; std::shared_ptr<const gx::TexturePixels> pixels; }; std::map<const gx::TexturePixels*,Copy> copied_; Stats stats_; Say say_=nullptr;
    struct Kept { GLuint id; std::shared_ptr<const gx::TexturePixels> pixels; }; std::map<const gx::TexturePixels*,Kept> textures_;
};
}
