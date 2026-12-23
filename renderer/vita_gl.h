#pragma once
// PS Vita: draws frame packets with vitaGL, with the programs of tev_cg.h. Compiled programs are found by the state that they are
// made from, meshes that the packets share stay in GPU memory, everything else is streamed. Textures are RGBA. Not drawn: texture matrix indices by vertex, prompts. The game's glow is left out as in the desktop renderer.
#include "gx_packets.h"
#include "tev_cg.h"
#include <vitaGL.h>
#include <bit>
#include <map>
#include <string>
#include <unordered_map>

namespace uc {
class VitaGl {
public:
    struct Stats { uint32_t draws=0,skipped=0,programs=0,failed=0,textures=0,copies=0,lost_copies=0,alpha_passes=0,errors=0; };
    using Say=void(*)(const char* format,...);
    void initialize(int width,int height,Say say);   // the size of the frame buffer that stands for GX's 640x480; vitaGL is running
    void render(const gx::FramePacket& packet);   // the draws and the picture copy
    void finish(const gx::FramePacket& packet) { if(packet.clear_after_copy) clear(packet,packet.texture_copy ? packet.texture_copy->source : packet.display_source); }   // the clear that ends a packet, after show()
    void release_unused();   // the textures, copies and meshes that only this renderer still holds; once a frame
    void show(int width,int height,const std::array<uint32_t,4>& source);   // the picture of the frame buffer on the display, without the swap
    bool separate_draws=false;   // a scene for each draw, for Vita3K: there draws of one scene lose data (another set in every run). Not seen on a console yet: compare both ways first.
    const Stats& stats() const { return stats_; }
private:
    struct Target { GLuint texture=0,frame=0; int width=0,height=0; };
    enum Uniform { projection,position_rows,normal_rows,material,ambient,light_color,light_cosine,light_distance,light_position,light_direction,texture_rows,post_rows,fog_rows,
        reg,reg_low,konst,alpha_reference,fog_offset,fog_color,fixed_alpha,map_size,ind_matrix,ind_scale,map0,part=map0+8,flip,kUniforms };
    struct Program { GLuint id=0; std::array<GLint,kUniforms> at{}; };
    // What the choice of programs depends on, as whole words, and the programs made for it
    using Key=std::array<uint32_t,108>; struct KeyHash { size_t operator()(const Key& k) const { uint32_t h=0; for(size_t i=0;i<28+(k[0]&15)*5+5;++i) h=(std::rotl(h,5)^k[i])*0x9E3779B1u; return h^h>>15; } };
    struct Pair { Program* program=nullptr; uint32_t maps=0,uv=0; bool indirect=false,normal=false,color0=false,color1=false; };   // no program: the draw is left out
    struct Mesh { std::shared_ptr<const gx::MeshBuffers> mesh; uint64_t rows=0; struct Form { uint32_t uses=0; GLuint vertices=0,indices=0; }; std::vector<Form> forms; };   // rows: the matrices that its vertices choose; a form: the attributes that one kind of program reads
    Target target(int width,int height,bool depth);
    Program* program(const std::string& vertex,const std::string& fragment);
    GLuint texture(const std::shared_ptr<const gx::TexturePixels>& pixels);
    const Pair& programs(const gx::DrawPacket& draw,bool indexed,bool normals,bool fixed_alpha);
    void draw(const gx::DrawPacket& draw);
    void quad(GLuint from,const Target& to,const std::array<float,4>& part,int kind,bool flip);
    void clear(const gx::FramePacket& packet,const std::array<uint32_t,4>& region);
    std::array<int,4> pixels(const std::array<uint32_t,4>& region) const;
    Target efb_; Program* copies_[3]{}; GLuint blank_=0; std::map<std::pair<std::string,std::string>,Program> programs_; struct Copy { Target target; std::shared_ptr<const gx::TexturePixels> pixels; }; std::map<const gx::TexturePixels*,Copy> copied_; Stats stats_; Say say_=nullptr;
    std::unordered_map<Key,Pair,KeyHash> pairs_; std::unordered_map<const gx::MeshBuffers*,Mesh> meshes_;
    struct Kept { GLuint id; std::shared_ptr<const gx::TexturePixels> pixels; }; std::map<const gx::TexturePixels*,Kept> textures_;
};
}
