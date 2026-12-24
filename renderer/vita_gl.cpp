#include "vita_gl.h"
#include "native_viewport.h"
#include "post_effects.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vitashark.h>
// vitaGL's own, not in its header
extern "C" { extern SceGxmContext* gxm_context; extern SceGxmShaderPatcher* gxm_shader_patcher; void scene_reset(void); }
// vitaGL makes the render target of a large frame buffer for one scene a frame, and beginning the next scene then waits for the GPU. The game's picture is left and entered
// again at each of its 16 copies. The programs link with --wrap for this call.
extern "C" int __real_sceGxmCreateRenderTarget(const SceGxmRenderTargetParams*,SceGxmRenderTarget**);
extern "C" int __wrap_sceGxmCreateRenderTarget(const SceGxmRenderTargetParams* asked,SceGxmRenderTarget** target) { SceGxmRenderTargetParams p=*asked; p.scenesPerFrame=8; const int r=__real_sceGxmCreateRenderTarget(&p,target); return r<0 ? __real_sceGxmCreateRenderTarget(asked,target) : r; }

namespace uc {
namespace {
const char* kQuadVertex="void main(float2 a_position, uniform float4 part, uniform float flip, float2 out v_uv : TEXCOORD0, float4 out v_position : POSITION) { v_uv=part.xy+a_position*part.zw; v_position=float4(a_position.x*2.0-1.0,(a_position.y*2.0-1.0)*flip,0.0,1.0); }";
const char* kQuadFragment[]={"return c;","return c.aaaa;","return float4(c.rgb,1.0);"};   // TextureChannels
constexpr size_t kRing=8*1024*1024;   // a frame of the fight needs about 1 MB; the GPU is at most two frames behind
float fog_float(uint32_t v) { return std::bit_cast<float>((v>>19&1)<<31|(v>>11&255)<<23|(v&2047)<<12); }
}
VitaGl::Target VitaGl::target(int width,int height,bool depth) {
    Target t{0,0,width,height}; glGenTextures(1,&t.texture); glBindTexture(GL_TEXTURE_2D,t.texture); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,width,height,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    glGenFramebuffers(1,&t.frame); glBindFramebuffer(GL_FRAMEBUFFER,t.frame); glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,t.texture,0);
    if(depth) { GLuint d; glGenRenderbuffers(1,&d); glBindRenderbuffer(GL_RENDERBUFFER,d); glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,width,height); glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,d); vglSetFramebufferStoreLoadMode(t.frame,GL_TRUE,GL_TRUE); }   // the depth has to outlive the picture copies
    return t;
}
VitaGl::Copier VitaGl::copier(const char* fragment) {
    const std::string text=std::string("float4 main(float2 v_uv : TEXCOORD0, uniform sampler2D map0) : COLOR { float4 c=tex2D(map0,v_uv); ")+fragment+" }"; const GLuint id=glCreateProgram();
    const auto attach=[&](GLenum type,const char* t) { const GLuint s=glCreateShader(type); glShaderSource(s,1,&t,nullptr); glCompileShader(s); glAttachShader(id,s); }; attach(GL_CG_VERTEX_SHADER_EXT,kQuadVertex); attach(GL_CG_FRAGMENT_SHADER_EXT,text.c_str());
    glBindAttribLocation(id,0,"a_position"); glLinkProgram(id); GLint ok=0; glGetProgramiv(id,GL_LINK_STATUS,&ok); if(!ok) throw std::runtime_error("the program for picture copies does not link");
    glUseProgram(id); glUniform1i(glGetUniformLocation(id,"map0"),0); return {id,glGetUniformLocation(id,"part"),glGetUniformLocation(id,"flip")};
}
constexpr uint32_t kProgramMagic=0x31504355;   // UCP1; another number when the compiler's options change
uint64_t text_hash(const void* data,size_t size,uint64_t h=0xCBF29CE484222325u) { for(size_t i=0;i<size;++i) h=(h^static_cast<const uint8_t*>(data)[i])*0x100000001B3u; return h; }
void VitaGl::load_programs() {
    if(kept_file_.empty()) return; std::FILE* f=std::fopen(kept_file_.c_str(),"rb"); if(!f) return; KeptProgram k; long good=0; bool whole=true;
    while(std::fread(&k,1,sizeof k,f)==sizeof k) {
        whole=false; if(k.magic!=kProgramMagic || k.size<16 || k.size>1<<20) break; void* code=std::malloc(k.size); if(!code) break;
        if(std::fread(code,1,k.size,f)!=k.size || uint32_t(text_hash(code,k.size))!=k.check || sceGxmProgramCheck(static_cast<const SceGxmProgram*>(code))<0 || sceGxmProgramGetSize(static_cast<const SceGxmProgram*>(code))>k.size) { std::free(code); break; }
        if(!kept_programs_.try_emplace(k.source,k.source_size,static_cast<const SceGxmProgram*>(code)).second) std::free(code); good=std::ftell(f); whole=true;
    }
    if(std::fseek(f,0,SEEK_END)==0 && std::ftell(f)!=good) whole=false; std::fclose(f); say_("%u kept programs\n",unsigned(kept_programs_.size()));
    if(!whole) { say_("the file of kept programs is damaged or old and starts anew\n"); std::remove(kept_file_.c_str()); }   // the ones that were read serve this run
}
VitaGl::Shader VitaGl::shader(const std::string& source,bool vertex) {
    const auto [found,fresh]=shaders_.try_emplace(source); Shader& s=found->second; if(!fresh) return s;
    const uint64_t hash=text_hash(source.data(),source.size(),vertex ? 0x84222325CBF29CE4u : 0xCBF29CE484222325u);
    if(const auto kept=kept_programs_.find(hash); kept!=kept_programs_.end() && kept->second.first==source.size()) { s.code=kept->second.second; if(sceGxmShaderPatcherRegisterProgram(gxm_shader_patcher,s.code,&s.id)<0) s.code=nullptr; else return s; }
    ++stats_.compiled; uint32_t size=source.size(); const SceGxmProgram* out=shark_compile_shader_extended(source.c_str(),&size,vertex ? SHARK_VERTEX_SHADER : SHARK_FRAGMENT_SHADER,SHARK_OPT_FAST,SHARK_ENABLE,SHARK_DISABLE,SHARK_ENABLE);
    if(!out) { say_("does not compile:\n%s\n",source.c_str()); shark_clear_output(); return s; }
    void* code=std::malloc(size); std::memcpy(code,out,size); shark_clear_output(); s.code=static_cast<const SceGxmProgram*>(code);
    if(!kept_file_.empty()) if(std::FILE* f=std::fopen(kept_file_.c_str(),"ab")) { const KeptProgram k{kProgramMagic,uint32_t(source.size()),hash,size,uint32_t(text_hash(code,size))}; std::fwrite(&k,1,sizeof k,f); std::fwrite(code,1,size,f); std::fclose(f); }
    if(sceGxmShaderPatcherRegisterProgram(gxm_shader_patcher,s.code,&s.id)<0) s.code=nullptr; return s;
}
VitaGl::Program* VitaGl::program(const std::string& vertex,const std::string& fragment,const Pair& reads,bool indexed) {
    const auto [found,fresh]=programs_.try_emplace({vertex,fragment}); Program& p=found->second; if(!fresh) return p.attributes ? &p : nullptr;
    const BufferedCg v=buffered_cg(vertex,true),f=buffered_cg(fragment,false); p.vertex_buffers=v.used; p.fragment_buffers=f.used; p.vertex=shader(v.source,true); p.fragment=shader(f.source,false); ++stats_.programs; if(!p.vertex.code || !p.fragment.code) { ++stats_.failed; return nullptr; }
    const auto find=[](const Shader& s,const char* n) { return sceGxmProgramFindParameterByName(s.code,n); };
    for(int m=0;m<8;++m) { const char name[]={'m','a','p',char('0'+m),0}; const auto* q=find(p.fragment,name); p.unit[m]=q ? sceGxmProgramParameterGetResourceIndex(q) : 255; }
    SceGxmVertexAttribute attributes[13]; int count=0; uint16_t at=0;
    const auto add=[&](const std::string& name,bool used,SceGxmAttributeFormat format,uint8_t size,uint16_t bytes) { if(!used) return; if(const auto* q=find(p.vertex,name.c_str())) attributes[count++]={0,at,uint8_t(format),size,uint16_t(sceGxmProgramParameterGetResourceIndex(q))}; at+=bytes; };
    add("a_position",true,SCE_GXM_ATTRIBUTE_FORMAT_F32,3,12); add("a_normal",reads.normal,SCE_GXM_ATTRIBUTE_FORMAT_F32,3,12); add("a_color0",reads.color0,SCE_GXM_ATTRIBUTE_FORMAT_U8N,4,4); add("a_color1",reads.color1,SCE_GXM_ATTRIBUTE_FORMAT_U8N,4,4);
    add("a_row",indexed,SCE_GXM_ATTRIBUTE_FORMAT_F32,1,4); for(int i=0;i<8;++i) add("a_uv"+std::to_string(i),reads.uv>>i&1,SCE_GXM_ATTRIBUTE_FORMAT_F32,2,8);
    const SceGxmVertexStream stream{at,SCE_GXM_INDEX_SOURCE_INDEX_16BIT}; if(const int e=sceGxmShaderPatcherCreateVertexProgram(gxm_shader_patcher,p.vertex.id,attributes,count,&stream,1,&p.attributes); e<0) { p.attributes=nullptr; ++stats_.failed; say_("vertex program: %X\n",unsigned(e)); return nullptr; }
    return &p;
}
SceGxmFragmentProgram* VitaGl::blended(Program& p,const SceGxmBlendInfo& blend) {
    uint32_t key; static_assert(sizeof key==sizeof blend); std::memcpy(&key,&blend,4); for(const auto& [k,f]:p.blended) if(k==key) return f;
    SceGxmFragmentProgram* f=nullptr; if(const int e=sceGxmShaderPatcherCreateFragmentProgram(gxm_shader_patcher,p.fragment.id,SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&blend,p.vertex.code,&f); e<0) { ++stats_.failed; say_("fragment program: %X\n",unsigned(e)); f=nullptr; }
    p.blended.emplace_back(key,f); return f;
}
const SceGxmTexture& VitaGl::texture(const std::shared_ptr<const gx::TexturePixels>& pixels,uint8_t mode) {
    Sampled* from=&blank_; GLuint id=blank_.id; bool several=false;
    if(pixels && pixels->gpu_only) { const auto c=copied_.find(pixels.get()); if(c!=copied_.end()) { from=&c->second; id=c->second.target.texture; } else ++stats_.lost_copies; }
    else if(pixels) {
        Kept& k=textures_[uintptr_t(pixels.get())]; from=&k; several=pixels->levels.size()>1;
        if(!k.id) { pixels->wait(); k.pixels=pixels; glGenTextures(1,&k.id); glBindTexture(GL_TEXTURE_2D,k.id); ++stats_.textures;
            for(size_t l=0;l<pixels->levels.size();++l) { const auto& level=pixels->levels[l]; glTexImage2D(GL_TEXTURE_2D,GLint(l),GL_RGBA,level.width,level.height,0,GL_RGBA,GL_UNSIGNED_BYTE,level.rgba.data()); std::vector<uint8_t>().swap(const_cast<gx::TextureLevel&>(level).rgba); } }   // nobody else reads them on this console, and they are most of the heap
        id=k.id;
    }
    for(const auto& [m,t]:from->modes) if(m==mode) return t;
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,id); const GLint wrap[]={GL_CLAMP_TO_EDGE,GL_REPEAT,GL_MIRRORED_REPEAT,GL_CLAMP_TO_EDGE}; const bool mips=(mode>>5&3) && several,linear=mode&128;
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap[mode&3]); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap[mode>>2&3]); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,mode&16 ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,!mips ? (linear ? GL_LINEAR : GL_NEAREST) : (mode>>5&3)==2 ? (linear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR) : (linear ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST));
    from->modes.reserve(8); return from->modes.emplace_back(mode,*vglGetGxmTexture(GL_TEXTURE_2D)).second;
}
std::byte* VitaGl::ring(size_t size) { size=(size+15)&~size_t(15); if(size>kRing) throw std::runtime_error("a draw is larger than the ring"); if(ring_at_+size>kRing) ring_at_=0; std::byte* p=ring_+ring_at_; ring_at_+=size; return p; }
void VitaGl::begin(const std::array<int,4>& clip) {
    glBindFramebuffer(GL_FRAMEBUFFER,efb_.frame); glViewport(0,0,efb_.width,efb_.height); glEnable(GL_SCISSOR_TEST); glScissor(clip[0],clip[1],clip[2],clip[3]); scene_reset(); told_=Told{}; told_.open=true; told_.clip=clip;
}
void VitaGl::end() {
    if(!told_.open) return; auto* c=gxm_context; sceGxmSetCullMode(c,SCE_GXM_CULL_NONE); sceGxmSetFrontDepthFunc(c,SCE_GXM_DEPTH_FUNC_ALWAYS); sceGxmSetBackDepthFunc(c,SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(c,SCE_GXM_DEPTH_WRITE_DISABLED); sceGxmSetBackDepthWriteEnable(c,SCE_GXM_DEPTH_WRITE_DISABLED); sceGxmSetFrontDepthBias(c,0,0); sceGxmSetBackDepthBias(c,0,0); told_=Told{};
}
void VitaGl::initialize(int width,int height,Say say) {
    say_=say; load_programs(); efb_=target(width,height,true); const uint8_t none[4]={}; glGenTextures(1,&blank_.id); glBindTexture(GL_TEXTURE_2D,blank_.id); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,none);
    for(int i=0;i<3;++i) copies_[i]=copier(kQuadFragment[i]);
    ring_=static_cast<std::byte*>(vglAlloc(kRing,VGL_MEM_RAM)); if(!ring_) throw std::runtime_error("no memory for the ring");
    glBindFramebuffer(GL_FRAMEBUFFER,efb_.frame); glDisable(GL_SCISSOR_TEST); glColorMask(1,1,1,1); glDepthMask(1); glClearColor(0,0,0,0); glClearDepthf(1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
}
std::array<int,4> VitaGl::pixels(const std::array<uint32_t,4>& r) const {
    const int x=r[0]*efb_.width/640,y=r[1]*efb_.height/480; return {x,y,std::max(1,int((r[0]+r[2])*efb_.width/640)-x),std::max(1,int((r[1]+r[3])*efb_.height/480)-y)};
}
void VitaGl::quad(GLuint from,const Target& to,const std::array<float,4>& part,int kind,bool flip) {
    static const float corners[]={0,0,1,0,0,1,1,1}; const Copier& p=copies_[kind]; end();
    const int w=(to.width+1)&~1,h=(to.height+1)&~1; const float area[]={part[0],part[1],part[2]*w/to.width,part[3]*h/to.height};   // vitaGL halves a viewport in whole numbers: an odd one is a pixel short, and the copy no longer meets the texels
    glBindFramebuffer(GL_FRAMEBUFFER,to.frame); glViewport(0,0,w,h); glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_POLYGON_OFFSET_FILL); glColorMask(1,1,1,1);
    glUseProgram(p.id); glUniform4fv(p.part,1,area); glUniform1f(p.flip,flip ? -1.f : 1.f); glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,from);
    for(GLenum f:{GL_TEXTURE_MIN_FILTER,GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D,f,GL_LINEAR);
    for(GLenum w:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D,w,GL_CLAMP_TO_EDGE);
    glBindBuffer(GL_ARRAY_BUFFER,0); for(int i=1;i<13;++i) glDisableVertexAttribArray(i); glEnableVertexAttribArray(0); glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,corners); glDrawArrays(GL_TRIANGLE_STRIP,0,4);
}
void VitaGl::clear(const gx::FramePacket& packet,const std::array<uint32_t,4>& region) {
    end(); const auto r=pixels(region); glBindFramebuffer(GL_FRAMEBUFFER,efb_.frame); glEnable(GL_SCISSOR_TEST); glScissor(r[0],r[1],r[2],r[3]); glColorMask(1,1,1,1); glDepthMask(1);
    const auto& c=packet.clear_color; glClearColor(c[0]/255.f,c[1]/255.f,c[2]/255.f,c[3]/255.f); glClearDepthf(packet.clear_depth/float(0xFFFFFF)); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
}
const VitaGl::Pair& VitaGl::programs(const gx::CurrentDraw& d,bool indexed,bool normals,bool fixed_alpha) {
    const uint32_t flags=uint32_t(fixed_alpha)<<8|uint32_t(indexed)<<9|uint32_t(normals)<<10; if(told_.pair && told_.program==d.versions.program && told_.program_textures==d.versions.textures && told_.flags==flags) return *told_.pair;
    const Pair& pair=find_programs(d,indexed,normals,fixed_alpha); told_.program=d.versions.program; told_.program_textures=d.versions.textures; told_.flags=flags; told_.pair=&pair; return pair;
}
const VitaGl::Pair& VitaGl::find_programs(const gx::CurrentDraw& d,bool indexed,bool normals,bool fixed_alpha) {
    const auto& u=d.uniforms; uint32_t copies=0; for(int m=0;m<8;++m) if(const auto& t=*d.textures[m]; t && t->gpu_only) copies|=1u<<m;
    // Everything that tev_cg and vertex_cg_key read, the stages in use last (KeyHash). A word too many only costs a second look at the text.
    Key words{}; size_t n=0; const auto add=[&](uint32_t w) { words[n++]=w; }; const auto& m=d.material; const uint32_t stages=std::min(m.stages&31,16u);
    add(m.stages); add(u.indirect[9]); add(std::bit_cast<uint32_t>(m.swaps)); add(u.pixel[0]>>16); add(u.fog[3]>>20); add(copies|uint32_t(fixed_alpha)<<8|uint32_t(indexed)<<9|uint32_t(normals)<<10); add(u.pixel[3]);
    for(uint32_t c:u.channels) add(c); for(uint32_t g:u.tex_gens) add(g);
    static const std::array<std::array<float,4>,3> kSame{{{1,0,0,0},{0,1,0,0},{0,0,1,0}}};    // which post matrices do something, and whether their third row does
    if(told_.posts_for!=d.versions.coords) { told_.posts_for=d.versions.coords; told_.posts=0; for(uint32_t i=0;i<8;++i) if(std::memcmp(&u.post_rows[i*3],&kSame,sizeof kSame)) told_.posts|=1u<<(8+i)|uint32_t(u.post_rows[i*3+2]!=kSame[2])<<(16+i); }
    uint32_t posts=told_.posts; for(uint32_t i=0;i<8;++i) posts|=(u.tex_posts[i]>>8&1)<<i; add(posts);
    n=28; for(uint32_t i=0;i<stages+1 && i<16;++i) { const auto& s=m.stage[i]; add(s.color); add(s.alpha); add(s.order); add(s.konst); add(u.ind_cmd[i]); }
    const auto [found,fresh]=pairs_.try_emplace(words); Pair& pair=found->second; if(!fresh) return pair;
    TevCgKey key; key.material=d.material; key.use_indirect(u); key.copies=copies; key.alpha=u.pixel[0]; key.fog=u.fog[3]; key.fixed_alpha=fixed_alpha;
    TevCg fragment=tev_cg(key); if(fragment.source.empty()) return pair;
    const VertexCg vertex=vertex_cg(vertex_cg_key(u,fragment,indexed,normals)); if(vertex.source.empty()) return pair;
    if(vertex.projected) { key.projected=vertex.projected; fragment=tev_cg(key); }
    pair={nullptr,fragment.maps,vertex.uv,fragment.indirect,vertex.normal,vertex.color0,vertex.color1}; pair.program=program(vertex.source,fragment.source,pair,indexed); return pair;
}
void VitaGl::draw_now(const gx::CurrentDraw& d) {
    const auto& [vertices,indices]=*d.mesh; if(indices.empty() || d.state.cull==3) return; const auto& u=d.uniforms; const auto& t=d.transforms; const auto& now=d.versions;
    if(vertices.size()>65535 || gx::has_texture_matrix_index(d.state)) { ++stats_.skipped; return; }
    // where it lands: one viewport for everything, the draw's own goes into the projection
    if(told_.state!=now.state) {
        told_.state=now.state; told_.projection=0; const auto v=d.state.viewport.value_or(std::array<float,6>{0,0,640,480,0,1}); area_=efb_viewport(v,efb_.width,efb_.height); depth_={v[4],v[5]-v[4]};
        int left=std::max(0,int(std::ceil(area_.x-.5f))),top=std::max(0,int(std::ceil(area_.y-.5f))),right=std::min(efb_.width,int(std::ceil(area_.x+area_.width-.5f))),bottom=std::min(efb_.height,int(std::ceil(area_.y+area_.height-.5f)));
        if(const auto& s=d.state.scissor) { left=std::max(left,(*s)[0]*efb_.width/640); top=std::max(top,(*s)[1]*efb_.height/480); right=std::min(right,((*s)[0]+(*s)[2])*efb_.width/640); bottom=std::min(bottom,((*s)[1]+(*s)[3])*efb_.height/480); }
        told_.nothing=right<=left || bottom<=top; if(!told_.nothing) if(const std::array<int,4> clip{left,top,right-left,bottom-top}; !told_.open || told_.clip!=clip) { begin(clip); told_.state=now.state; }
    }
    if(told_.nothing) return;
    // the programs
    const bool indexed=d.state.descriptors[0]!=gx::Mode::none; const uint32_t row=t.current&63; bool normals=true;
    const auto loaded=[&](uint32_t r) { r&=31; for(uint32_t i=0;i<3;++i) if(!t.loaded_normal_rows[r+i]) return false; return true; };
    Mesh& mesh=meshes_[uintptr_t(d.mesh.get())]; if(!mesh.mesh) { mesh.mesh=d.mesh; mesh.born=frame_; young_.emplace_back(frame_,uintptr_t(d.mesh.get())); for(const auto& v:vertices) mesh.rows|=uint64_t(1)<<(v.position_matrix&63); }
    if(indexed) for(uint64_t used=mesh.rows;used && normals;used&=used-1) normals=loaded(uint32_t(std::countr_zero(used))); else normals=loaded(row);
    auto blend=d.blend; if(blend.mode==2) { constexpr uint8_t exact[8][2]={{0,0},{2,0},{3,0},{1,0},{0,3},{0,1},{3,3},{1,3}}; blend.source=blend.logic<8 ? exact[blend.logic][0] : 1; blend.destination=blend.logic<8 ? exact[blend.logic][1] : 0; blend.mode=1; }
    // GX can write a fixed alpha beside the blended color. The program writes it, unless the blending needs the draw's own alpha: then 0 is still possible in one pass.
    const bool fixed=(u.pixel[2]&256) && blend.alpha_write,needs_alpha=blend.mode==1 && ((blend.source&6)==4 || (blend.destination&6)==4),zero=fixed && needs_alpha && !(u.pixel[2]&255),second=fixed && needs_alpha && !zero;
    const Pair& pair=programs(d,indexed,normals,fixed && !needs_alpha); Program* p=pair.program; if(!p) { ++stats_.skipped; return; }
    // the vertices, with what the program reads, and the indices after them
    size_t stride=3+(pair.normal ? 3 : 0)+pair.color0+pair.color1+indexed; for(int i=0;i<8;++i) stride+=(pair.uv>>i&1)*2; const size_t index_at=stride*4*vertices.size(),bytes=index_at+indices.size()*2;
    const auto pack=[&](std::byte* data) {
        float* to=reinterpret_cast<float*>(data); const auto put=[&](const float* from,int n) { for(int i=0;i<n;++i) *to++=from[i]; };
        for(const auto& v:vertices) {
            put(v.position.data(),3); if(pair.normal) put(v.normal.data(),3); if(pair.color0) *to++=std::bit_cast<float>(v.color[0]); if(pair.color1) *to++=std::bit_cast<float>(v.color[1]); if(indexed) *to++=v.position_matrix;
            for(uint32_t left=pair.uv;left;left&=left-1) put(v.texcoord[std::countr_zero(left)].data(),2);
        }
        std::copy(indices.begin(),indices.end(),reinterpret_cast<uint16_t*>(data+index_at));
    };
    std::byte* geometry=nullptr;
    if(mesh.born!=frame_) {
        const uint32_t uses=1u<<31|pair.uv|uint32_t(pair.normal)<<8|uint32_t(pair.color0)<<9|uint32_t(pair.color1)<<10|uint32_t(indexed)<<11; auto form=std::ranges::find(mesh.forms,uses,&Mesh::Form::uses);
        if(form==mesh.forms.end()) { form=mesh.forms.insert(form,{uses,static_cast<std::byte*>(vglAlloc(bytes,VGL_MEM_RAM))}); if(form->data) pack(form->data); }
        geometry=form->data;
    }
    if(!geometry) pack(geometry=ring(bytes));
    // Uniforms: a buffer is sent when its version is another one than before, or when this draw needs more of it.
    auto* c=gxm_context; const auto vertex_buffer=[&](int i,const void* data) { sceGxmSetVertexUniformBuffer(c,i,data); }; const uint32_t last=indexed ? 64-std::countl_zero(mesh.rows)+2 : 3;
    if(told_.projection!=now.projection || told_.fog!=now.few) {
        told_.projection=now.projection; told_.fog=now.few; gx::Projection projection=t.projection; const auto fog=uc::fog_rows(u,projection); const float w=efb_.width,h=efb_.height;
        const float sx=area_.width/w,sy=area_.height/h,tx=(2*area_.x+area_.width)/w-1,ty=(2*area_.y+area_.height)/h-1;
        for(int i=0;i<4;++i) { const float pw=projection[3][i]; projection[0][i]=projection[0][i]*sx+pw*tx; projection[1][i]=projection[1][i]*sy+pw*ty; projection[2][i]=2*(projection[2][i]*depth_[1]+pw*depth_[0])-pw; }   // GL's depth runs from -w to w
        std::byte* b=ring(96); std::memcpy(b,projection.data(),64); for(int i=0;i<2;++i) std::memcpy(b+64+16*i,fog[i].data(),8); vertex_buffer(0,b);
    }
    if(const uint32_t first=indexed ? 0 : row,n=std::min(last,64u); told_.rows!=now.rows || told_.row!=first || told_.row_count<n) { told_.rows=now.rows; told_.row=first; told_.row_count=n; std::byte* b=ring(n*16); std::memcpy(b,t.position_rows[first].data(),n*16); vertex_buffer(1,b); }
    if(p->vertex_buffers&4) if(const uint32_t first=indexed ? 0 : row&31,n=std::min(last,32u); told_.normals!=now.normals || told_.normal!=first || told_.normal_count<n) {
        told_.normals=now.normals; told_.normal=first; told_.normal_count=n; float* b=reinterpret_cast<float*>(ring(n*16)); vertex_buffer(2,b); for(uint32_t i=0;i<n;++i) { for(int k=0;k<3;++k) *b++=t.normal_rows[first+i][k]; *b++=0; }
    }
    if((p->vertex_buffers&8) && told_.lights!=now.lights) {
        told_.lights=now.lights; auto* b=reinterpret_cast<std::array<float,4>*>(ring(44*16)); vertex_buffer(3,b); std::copy(u.materials.begin(),u.materials.end(),b); std::copy(u.ambient.begin(),u.ambient.end(),b+2);
        for(int i=0;i<8;++i) { const auto& g=u.lights[i]; auto light=g.color; for(auto& x:light) x/=255; b[4+i]=light; b[12+i]=g.cosine; b[20+i]=g.distance; b[28+i]=g.position; b[36+i]=g.direction; }
    }
    if((p->vertex_buffers&16) && told_.coords!=now.coords) { told_.coords=now.coords; std::byte* b=ring(48*16); std::memcpy(b,u.tex_rows.data(),24*16); std::memcpy(b+24*16,u.post_rows.data(),24*16); vertex_buffer(4,b); }
    if((p->fragment_buffers&1) && told_.registers!=now.registers) {
        told_.registers=now.registers; auto* b=reinterpret_cast<float*>(ring(12*16)); sceGxmSetFragmentUniformBuffer(c,0,b); std::memcpy(b,u.registers.data(),64); for(int i=0;i<16;++i) b[16+i]=float(int(std::floor(u.registers[i/4][i%4]*255+.5f))&255)/255; std::memcpy(b+32,u.konst.data(),64);
    }
    if((p->fragment_buffers&2) && (pair.indirect || told_.few!=now.few)) {
        told_.few=now.few; auto* b=reinterpret_cast<std::array<float,4>*>(ring((pair.indirect ? 20 : 2)*16)); sceGxmSetFragmentUniformBuffer(c,1,b); b[0]={float(u.pixel[0]&255),float(u.pixel[0]>>8&255),fog_float(u.fog[3]&0xFFFFF),(u.pixel[2]&255)/255.f}; b[1]={(u.fog[4]>>16&255)/255.f,(u.fog[4]>>8&255)/255.f,(u.fog[4]&255)/255.f,0};
        if(pair.indirect) {
            for(int m=0;m<8;++m) { const auto& x=*d.textures[m]; const bool there=x && !x->levels.empty(); b[2+m]={there ? float(x->levels[0].width) : 1.f,there ? float(x->levels[0].height) : 1.f,0,0}; }
            const auto r=indirect_rows(u); std::copy(r.matrix.begin(),r.matrix.end(),b+10); std::copy(r.scale.begin(),r.scale.end(),b+16);
        }
    }
    if(told_.textures!=now.textures || told_.maps_of!=&pair) { told_.textures=now.textures; told_.maps_of=&pair;
    for(uint32_t left_maps=pair.maps;left_maps;left_maps&=left_maps-1) { const int m=std::countr_zero(left_maps); if(p->unit[m]<16) sceGxmSetFragmentTexture(c,p->unit[m],&texture(*d.textures[m],d.wrap[m])); }
    }
    // fixed state
    constexpr uint8_t sources[]={SCE_GXM_BLEND_FACTOR_ZERO,SCE_GXM_BLEND_FACTOR_ONE,SCE_GXM_BLEND_FACTOR_DST_COLOR,SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR,SCE_GXM_BLEND_FACTOR_SRC_ALPHA,SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,SCE_GXM_BLEND_FACTOR_DST_ALPHA,SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA},
        destinations[]={SCE_GXM_BLEND_FACTOR_ZERO,SCE_GXM_BLEND_FACTOR_ONE,SCE_GXM_BLEND_FACTOR_SRC_COLOR,SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR,SCE_GXM_BLEND_FACTOR_SRC_ALPHA,SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,SCE_GXM_BLEND_FACTOR_DST_ALPHA,SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA};
    SceGxmBlendInfo mix{}; mix.colorMask=(blend.color_write ? SCE_GXM_COLOR_MASK_R|SCE_GXM_COLOR_MASK_G|SCE_GXM_COLOR_MASK_B : 0)|(blend.alpha_write && !second ? SCE_GXM_COLOR_MASK_A : 0); if(second) ++stats_.alpha_passes;
    mix.colorFunc=mix.alphaFunc=SCE_GXM_BLEND_FUNC_NONE; mix.colorSrc=mix.alphaSrc=SCE_GXM_BLEND_FACTOR_ONE; mix.colorDst=mix.alphaDst=SCE_GXM_BLEND_FACTOR_ZERO;
    if(blend.mode) { const bool minus=blend.mode==3; const uint8_t from=minus ? SCE_GXM_BLEND_FACTOR_ONE : sources[blend.source&7],to=minus ? SCE_GXM_BLEND_FACTOR_ONE : destinations[blend.destination&7];
        mix.colorFunc=minus ? SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT : SCE_GXM_BLEND_FUNC_ADD; mix.alphaFunc=minus && !fixed ? SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT : SCE_GXM_BLEND_FUNC_ADD; mix.colorSrc=from; mix.colorDst=to; mix.alphaSrc=zero ? SCE_GXM_BLEND_FACTOR_ZERO : fixed ? SCE_GXM_BLEND_FACTOR_ONE : from; mix.alphaDst=fixed ? SCE_GXM_BLEND_FACTOR_ZERO : to; }
    SceGxmFragmentProgram* fragment=blended(*p,mix); if(!fragment) { ++stats_.skipped; return; }
    if(told_.vertex!=p->attributes) { told_.vertex=p->attributes; sceGxmSetVertexProgram(c,p->attributes); } if(told_.fragment!=fragment) { told_.fragment=fragment; sceGxmSetFragmentProgram(c,fragment); }
    const uint32_t z=u.pixel[1]&31; if(told_.depth!=z) {
        told_.depth=z; const auto func=z&1 ? SceGxmDepthFunc((z>>1&7)<<22) : SCE_GXM_DEPTH_FUNC_ALWAYS; const auto write=(z&17)==17 ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED;
        sceGxmSetFrontDepthFunc(c,func); sceGxmSetBackDepthFunc(c,func); sceGxmSetFrontDepthWriteEnable(c,write); sceGxmSetBackDepthWriteEnable(c,write);
    }
    if(const int bias=blend.mode==1 && (z&17)==1; told_.bias!=bias) { told_.bias=bias; sceGxmSetFrontDepthBias(c,bias*-2,bias*-8); sceGxmSetBackDepthBias(c,bias*-2,bias*-8); }   // decal_bias.h
    if(told_.cull!=d.state.cull) { told_.cull=d.state.cull; sceGxmSetCullMode(c,d.state.cull==1 ? SCE_GXM_CULL_CCW : d.state.cull ? SCE_GXM_CULL_CW : SCE_GXM_CULL_NONE); }
    sceGxmSetVertexStream(c,0,geometry); const bool lines=d.primitive>=0xA8; const auto mode=[&](SceGxmPolygonMode m) { sceGxmSetFrontPolygonMode(c,m); sceGxmSetBackPolygonMode(c,m); };
    if(lines) mode(SCE_GXM_POLYGON_MODE_LINE);
    if(const int e=sceGxmDraw(c,lines ? SCE_GXM_PRIMITIVE_LINES : SCE_GXM_PRIMITIVE_TRIANGLES,SCE_GXM_INDEX_FORMAT_U16,geometry+index_at,indices.size()); e<0 && stats_.errors++<10) say_("GXM error %X at a draw of %d vertices\n",unsigned(e),int(vertices.size()));
    if(lines) mode(SCE_GXM_POLYGON_MODE_TRIANGLE_FILL); ++stats_.draws; if(separate_draws) { end(); glFlush(); }
}
void VitaGl::render(const gx::FramePacket& packet) {
    for(const auto& d:packet.draws) {
        if(gx::bloom_composite(d)) continue; const auto address=[](const auto& block) { return uintptr_t(&*block); }; const uintptr_t t=address(d.transforms),u=address(d.uniforms),own=++packet_draws_;
        const std::shared_ptr<const gx::MeshBuffers> mesh=d.mesh ? d.mesh : std::make_shared<const gx::MeshBuffers>(gx::MeshBuffers{d.vertices,d.indices});
        gx::CurrentDraw now{d.primitive,mesh,*d.state,*d.transforms,*d.uniforms,d.material,d.blend,{},d.texture_wrap,d.texture_bank,{address(d.state),t,t,t,u,u,u,u,own,own}}; now.textures[0]=&d.texture; for(int m=1;m<8;++m) now.textures[m]=&d.texture_maps[m-1]; draw_now(now);
    }
    end();   // the addresses of blocks count within a packet only
    if(const auto& c=packet.texture_copy) {
        std::erase_if(copied_,[&](auto& c) { if(c.second.pixels.use_count()>1) return false; c.second.pixels.reset(); spare_.push_back(std::move(c.second)); return true; });   // the GPU works in order, so a new copy cannot overtake a draw that samples the old one
        const auto& pixels=*c->target; auto& kept=copied_[c->target.get()]; auto& t=kept.target; const int width=pixels.levels[0].width,height=pixels.levels[0].height; ++stats_.copies;
        if(!t.texture) { if(const auto s=std::ranges::find_if(spare_,[&](const Copy& x) { return x.target.width==width && x.target.height==height; }); s!=spare_.end()) { kept=std::move(*s); spare_.erase(s); } else t=target(width,height,false); } kept.pixels=c->target;
        const auto& r=c->source; quad(efb_.texture,t,{r[0]/640.f,r[1]/480.f,r[2]/640.f,r[3]/480.f},int(pixels.channels),false);
    }
}
void VitaGl::release_unused() {
    std::erase_if(retired_,[&](const auto& m) { if(frame_-m.first<3) return false; vglFree(m.second); return true; });   // the GPU has read it
    // Late scenes keep about 20,000 meshes, and to ask each of them costs the reader's thread a cache miss or two. Most meshes that go were made for one picture: those are asked
    // after each of their first pictures. The others take turns. A mesh that stays longer only costs memory: it is held here, so its address cannot become another one's.
    const auto unused=[&](uintptr_t,const Mesh& m) { if(m.mesh.use_count()>1) return false; for(const auto& f:m.forms) retire(f.data); return true; };
    std::erase_if(young_,[&](const auto& y) { return meshes_.erase_one(y.second,unused) || frame_-y.first>=4; });
    meshes_.erase_part(sweep_++%64,64,unused);
    textures_.erase_if([](uintptr_t,const Kept& t) { if(t.pixels.use_count()>1) return false; glDeleteTextures(1,&t.id); return true; });
}
void VitaGl::show(int width,int height,const std::array<uint32_t,4>& r) { ++frame_; quad(efb_.texture,Target{0,0,width,height},{r[0]/640.f,r[1]/480.f,r[2]/640.f,r[3]/480.f},2,true); }
}
