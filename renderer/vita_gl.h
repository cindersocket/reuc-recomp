#pragma once
// PS Vita: draws frame packets, or what the command reader has at the moment (draw_now), with the programs of tev_cg.h. vitaGL sets the console up and does textures, picture copies and clears; the draws go to its GXM context directly,
// because vitaGL sends every uniform of a program again for each draw. Compiled programs are found by the state that they are
// made from, meshes that the packets share stay in GPU memory, everything else is streamed. Textures are RGBA. Not drawn: texture matrix indices by vertex, prompts. The game's glow is left out as in the desktop renderer.
#include "gx_command.h"
#include "gx_packets.h"
#include "render_scale.h"
#include "tev_cg.h"
#include <psp2/gxm.h>
#include <vitaGL.h>
#include <bit>
#include <map>
#include <string>
#include <unordered_map>

namespace uc {
class VitaGl {
public:
    struct Stats { uint32_t draws=0,skipped=0,programs=0,failed=0,textures=0,copies=0,lost_copies=0,alpha_passes=0,errors=0,compiled=0; };
    using Say=void(*)(const char* format,...);
    // Compiling a program takes the console half a second and more. With a file here (before initialize), what this console compiled is kept there and found again at the
    // next start. It is made with the user's own compiler on the user's console and is not for passing on.
    void keep_programs(const char* file) { kept_file_=file; }
    void initialize(int width,int height,Say say);   // the size of the frame buffer that stands for GX's 640x480; vitaGL is running
    void draw_now(const gx::CurrentDraw& draw);
    void render(const gx::FramePacket& packet);   // the draws and the picture copy
    void finish(const gx::FramePacket& packet) { if(packet.clear_after_copy) clear(packet,packet.texture_copy ? packet.texture_copy->source : packet.display_source); }   // the clear that ends a packet, after show()
    void release_unused();   // the textures, copies and meshes that only this renderer still holds; once a frame
    void show(int width,int height,const std::array<uint32_t,4>& source);   // the picture of the frame buffer on the display, without the swap
    bool separate_draws=false;   // a scene for each draw, for Vita3K: there draws of one scene lose data (another set in every run). Not seen on a console yet: compare both ways first.
    const Stats& stats() const { return stats_; }
private:
    struct Target { GLuint texture=0,frame=0; int width=0,height=0; };
    struct Copier { GLuint id=0; GLint part=-1,flip=-1; };   // a program for a whole picture
    struct Shader { SceGxmShaderPatcherId id=nullptr; const SceGxmProgram* code=nullptr; };
    struct Program {
        Shader vertex,fragment; SceGxmVertexProgram* attributes=nullptr; std::vector<std::pair<uint32_t,SceGxmFragmentProgram*>> blended;   // by SceGxmBlendInfo
        std::array<uint8_t,8> unit{}; uint32_t vertex_buffers=0,fragment_buffers=0;   // bits: BufferedCg::used
    };
    // What the choice of programs depends on, as whole words, and the programs made for it
    using Key=std::array<uint32_t,108>; struct KeyHash { size_t operator()(const Key& k) const { uint32_t h=0; for(size_t i=0;i<28+(k[0]&15)*5+5;++i) h=(std::rotl(h,5)^k[i])*0x9E3779B1u; return h^h>>15; } };
    struct Pair { Program* program=nullptr; uint32_t maps=0,uv=0; bool indirect=false,normal=false,color0=false,color1=false; };   // no program: the draw is left out
    struct Mesh { std::shared_ptr<const gx::MeshBuffers> mesh; uint64_t rows=0; struct Form { uint32_t uses=0; std::byte* data=nullptr;  }; std::vector<Form> forms; uint32_t born=0; };   // rows: the matrices that its vertices choose; a form: the attributes that one kind of program reads, the indices after them; born: a mesh gets its memory in the second frame that draws it
    Target target(int width,int height,bool depth);
    Copier copier(const char* fragment);
    Shader shader(const std::string& source,bool vertex);
    struct KeptProgram { uint32_t magic,source_size; uint64_t source; uint32_t size,check; };   // and the code after it
    std::string kept_file_; std::unordered_map<uint64_t,std::pair<uint32_t,const SceGxmProgram*>> kept_programs_;   // by the hash of the text, with the size of the text
    void load_programs();
    Program* program(const std::string& vertex,const std::string& fragment,const Pair& reads,bool indexed);
    SceGxmFragmentProgram* blended(Program& program,const SceGxmBlendInfo& blend);
    const SceGxmTexture& texture(const std::shared_ptr<const gx::TexturePixels>& pixels,uint8_t mode);
    std::byte* ring(size_t size);   // memory for one use by the GPU
    void retire(void* memory) { retired_.emplace_back(frame_,memory); }
    void begin(const std::array<int,4>& clip);   // the scene and the part of the picture to draw in; forgets what GXM was told
    void end();   // GXM's state as vitaGL left it
    const Pair& programs(const gx::CurrentDraw& draw,bool indexed,bool normals,bool fixed_alpha);
    const Pair& find_programs(const gx::CurrentDraw& draw,bool indexed,bool normals,bool fixed_alpha);
    void quad(GLuint from,const Target& to,const std::array<float,4>& part,int kind,bool flip);
    void clear(const gx::FramePacket& packet,const std::array<uint32_t,4>& region);
    std::array<int,4> pixels(const std::array<uint32_t,4>& region) const;
    Target efb_; Copier copies_[3]{}; std::map<std::string,Shader> shaders_; std::map<std::pair<std::string,std::string>,Program> programs_;
    // spare_: targets of copies that nobody samples any more, for the next copy of that size; vitaGL has 47 and gives a deleted one back late
    struct Sampled { std::vector<std::pair<uint8_t,SceGxmTexture>> modes; }; struct Copy : Sampled { Target target; std::shared_ptr<const gx::TexturePixels> pixels; }; std::unordered_map<const gx::TexturePixels*,Copy> copied_; std::vector<Copy> spare_; Stats stats_; Say say_=nullptr;
    std::unordered_map<Key,Pair,KeyHash> pairs_; gx::FrontMap<uintptr_t,Mesh,11> meshes_; std::vector<std::pair<uint32_t,uintptr_t>> young_; size_t sweep_=0;   // by address; the new ones
    std::byte* ring_=nullptr; size_t ring_at_=0; uint32_t frame_=0; std::vector<std::pair<uint32_t,void*>> retired_;
    // what GXM was told last; -1 or null: nothing
    struct Told {
        bool open=false,nothing=false; std::array<int,4> clip{}; const void *vertex=nullptr,*fragment=nullptr; uint32_t depth=~0u,cull=~0u; int bias=-1;
        uintptr_t state=0,projection=0,fog=0,rows=0,normals=0,lights=0,coords=0,registers=0,few=0,textures=0,program=0,program_textures=0,posts_for=0;   // versions; nothing: the draw's part of the picture is empty
        uint32_t row=~0u,row_count=0,normal=~0u,normal_count=0,flags=~0u,posts=0; const Pair *pair=nullptr,*maps_of=nullptr;
    } told_; uintptr_t packet_draws_=0; EfbViewport area_{}; std::array<float,2> depth_{};   // of the state in told_
    struct Kept : Sampled { GLuint id=0; std::shared_ptr<const gx::TexturePixels> pixels; }; gx::FrontMap<uintptr_t,Kept,9> textures_; Kept blank_;
};
}
