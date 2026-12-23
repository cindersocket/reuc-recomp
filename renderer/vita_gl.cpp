#include "vita_gl.h"
#include "native_viewport.h"
#include "post_effects.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace uc {
namespace {
const char* kQuadVertex="void main(float2 a_position, uniform float4 part, uniform float flip, float2 out v_uv : TEXCOORD0, float4 out v_position : POSITION) { v_uv=part.xy+a_position*part.zw; v_position=float4(a_position.x*2.0-1.0,(a_position.y*2.0-1.0)*flip,0.0,1.0); }";
const char* kQuadFragment[]={"return c;","return c.aaaa;","return float4(c.rgb,1.0);"};   // TextureChannels
float fog_float(uint32_t v) { return std::bit_cast<float>((v>>19&1)<<31|(v>>11&255)<<23|(v&2047)<<12); }
}
VitaGl::Target VitaGl::target(int width,int height,bool depth) {
    Target t{0,0,width,height}; glGenTextures(1,&t.texture); glBindTexture(GL_TEXTURE_2D,t.texture); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,width,height,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    glGenFramebuffers(1,&t.frame); glBindFramebuffer(GL_FRAMEBUFFER,t.frame); glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,t.texture,0);
    if(depth) { GLuint d; glGenRenderbuffers(1,&d); glBindRenderbuffer(GL_RENDERBUFFER,d); glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT24,width,height); glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,d); vglSetFramebufferStoreLoadMode(t.frame,GL_TRUE,GL_TRUE); }   // the depth has to outlive the picture copies
    return t;
}
VitaGl::Program* VitaGl::program(const std::string& vertex,const std::string& fragment) {
    const auto [found,fresh]=programs_.try_emplace({vertex,fragment}); Program& p=found->second; if(!fresh) return p.id ? &p : nullptr;
    const auto compile=[&](GLenum type,const std::string& text) { const GLuint s=glCreateShader(type); const char* t=text.c_str(); glShaderSource(s,1,&t,nullptr); glCompileShader(s); GLint ok=0; glGetShaderiv(s,GL_COMPILE_STATUS,&ok); if(!ok) say_("does not compile:\n%s\n",t); return ok ? s : 0; };
    const GLuint v=compile(GL_CG_VERTEX_SHADER_EXT,vertex),f=compile(GL_CG_FRAGMENT_SHADER_EXT,fragment); ++stats_.programs; if(!v || !f) { ++stats_.failed; return nullptr; }
    const GLuint id=glCreateProgram(); glAttachShader(id,v); glAttachShader(id,f); const char* names[]={"a_position","a_normal","a_color0","a_color1","a_row","a_uv0","a_uv1","a_uv2","a_uv3","a_uv4","a_uv5","a_uv6","a_uv7"};
    for(int i=0;i<13;++i) if(vertex.find(names[i])!=std::string::npos) glBindAttribLocation(id,i,names[i]);
    glLinkProgram(id); GLint ok=0; glGetProgramiv(id,GL_LINK_STATUS,&ok); if(!ok) { ++stats_.failed; say_("does not link:\n%s\n%s\n",vertex.c_str(),fragment.c_str()); return nullptr; }
    const char* uniforms[]={"projection","position_rows","normal_rows","material","ambient","light_color","light_cosine","light_distance","light_position","light_direction","texture_rows","post_rows","fog_rows",
        "reg","reg_low","konst","alpha_reference","fog_offset","fog_color","fixed_alpha","map_size","ind_matrix","ind_scale","map0","map1","map2","map3","map4","map5","map6","map7","part","flip"};
    static_assert(std::size(uniforms)==kUniforms); p.id=id; for(int i=0;i<kUniforms;++i) p.at[i]=glGetUniformLocation(id,uniforms[i]);
    glUseProgram(id); for(int m=0;m<8;++m) if(p.at[map0+m]>=0) glUniform1i(p.at[map0+m],m);
    return &p;
}
GLuint VitaGl::texture(const std::shared_ptr<const gx::TexturePixels>& pixels) {
    if(!pixels) return blank_;
    if(pixels->gpu_only) { const auto c=copied_.find(pixels.get()); if(c!=copied_.end()) return c->second.target.texture; ++stats_.lost_copies; return blank_; }
    const auto found=textures_.find(pixels.get()); if(found!=textures_.end()) return found->second.id;
    pixels->wait(); GLuint id; glGenTextures(1,&id); glBindTexture(GL_TEXTURE_2D,id); ++stats_.textures;
    for(size_t l=0;l<pixels->levels.size();++l) { const auto& level=pixels->levels[l]; glTexImage2D(GL_TEXTURE_2D,GLint(l),GL_RGBA,level.width,level.height,0,GL_RGBA,GL_UNSIGNED_BYTE,level.rgba.data()); }
    textures_.emplace(pixels.get(),Kept{id,pixels}); return id;
}
void VitaGl::initialize(int width,int height,Say say) {
    say_=say; efb_=target(width,height,true); const uint8_t none[4]={}; glGenTextures(1,&blank_); glBindTexture(GL_TEXTURE_2D,blank_); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,none);
    for(int i=0;i<3;++i) copies_[i]=program(kQuadVertex,std::string("float4 main(float2 v_uv : TEXCOORD0, uniform sampler2D map0) : COLOR { float4 c=tex2D(map0,v_uv); ")+kQuadFragment[i]+" }");
    glBindFramebuffer(GL_FRAMEBUFFER,efb_.frame); glDisable(GL_SCISSOR_TEST); glColorMask(1,1,1,1); glDepthMask(1); glClearColor(0,0,0,0); glClearDepthf(1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
}
std::array<int,4> VitaGl::pixels(const std::array<uint32_t,4>& r) const {
    const int x=r[0]*efb_.width/640,y=r[1]*efb_.height/480; return {x,y,std::max(1,int((r[0]+r[2])*efb_.width/640)-x),std::max(1,int((r[1]+r[3])*efb_.height/480)-y)};
}
void VitaGl::quad(GLuint from,const Target& to,const std::array<float,4>& part,int kind,bool flip) {
    static const float corners[]={0,0,1,0,0,1,1,1}; Program* p=copies_[kind]; if(!p) return;
    const int w=(to.width+1)&~1,h=(to.height+1)&~1; const float area[]={part[0],part[1],part[2]*w/to.width,part[3]*h/to.height};   // vitaGL halves a viewport in whole numbers: an odd one is a pixel short, and the copy no longer meets the texels
    glBindFramebuffer(GL_FRAMEBUFFER,to.frame); glViewport(0,0,w,h); glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_POLYGON_OFFSET_FILL); glColorMask(1,1,1,1);
    glUseProgram(p->id); glUniform4fv(p->at[Uniform::part],1,area); glUniform1f(p->at[Uniform::flip],flip ? -1.f : 1.f); glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,from);
    for(GLenum f:{GL_TEXTURE_MIN_FILTER,GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D,f,GL_LINEAR);
    for(GLenum w:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D,w,GL_CLAMP_TO_EDGE);
    glBindBuffer(GL_ARRAY_BUFFER,0); for(int i=1;i<13;++i) glDisableVertexAttribArray(i); glEnableVertexAttribArray(0); glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,corners); glDrawArrays(GL_TRIANGLE_STRIP,0,4);
}
void VitaGl::clear(const gx::FramePacket& packet,const std::array<uint32_t,4>& region) {
    const auto r=pixels(region); glBindFramebuffer(GL_FRAMEBUFFER,efb_.frame); glEnable(GL_SCISSOR_TEST); glScissor(r[0],r[1],r[2],r[3]); glColorMask(1,1,1,1); glDepthMask(1);
    const auto& c=packet.clear_color; glClearColor(c[0]/255.f,c[1]/255.f,c[2]/255.f,c[3]/255.f); glClearDepthf(packet.clear_depth/float(0xFFFFFF)); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
}
const VitaGl::Pair& VitaGl::programs(const gx::DrawPacket& d,bool indexed,bool normals,bool fixed_alpha) {
    const auto& u=*d.uniforms; uint32_t copies=0; for(int m=0;m<8;++m) if(const auto& t=m ? d.texture_maps[m-1] : d.texture; t && t->gpu_only) copies|=1u<<m;
    // Everything that tev_cg and vertex_cg_key read, the stages in use last (KeyHash). A word too many only costs a second look at the text.
    Key words{}; size_t n=0; const auto add=[&](uint32_t w) { words[n++]=w; }; const auto& m=d.material; const uint32_t stages=std::min(m.stages&31,16u);
    add(m.stages); add(u.indirect[9]); add(std::bit_cast<uint32_t>(m.swaps)); add(u.pixel[0]>>16); add(u.fog[3]>>20); add(copies|uint32_t(fixed_alpha)<<8|uint32_t(indexed)<<9|uint32_t(normals)<<10); add(u.pixel[3]);
    for(uint32_t c:u.channels) add(c); for(uint32_t g:u.tex_gens) add(g);
    static const std::array<std::array<float,4>,3> kSame{{{1,0,0,0},{0,1,0,0},{0,0,1,0}}}; uint32_t posts=0;   // which post matrices do something, and whether their third row does
    for(uint32_t i=0;i<8;++i) { posts|=(u.tex_posts[i]>>8&1)<<i; if(std::memcmp(&u.post_rows[i*3],&kSame,sizeof kSame)) posts|=1u<<(8+i)|uint32_t(u.post_rows[i*3+2]!=kSame[2])<<(16+i); } add(posts);
    n=28; for(uint32_t i=0;i<stages+1 && i<16;++i) { const auto& s=m.stage[i]; add(s.color); add(s.alpha); add(s.order); add(s.konst); add(u.ind_cmd[i]); }
    const auto [found,fresh]=pairs_.try_emplace(words); Pair& pair=found->second; if(!fresh) return pair;
    TevCgKey key; key.material=d.material; key.use_indirect(u); key.copies=copies; key.alpha=u.pixel[0]; key.fog=u.fog[3]; key.fixed_alpha=fixed_alpha;
    TevCg fragment=tev_cg(key); if(fragment.source.empty()) return pair;
    const VertexCg vertex=vertex_cg(vertex_cg_key(u,fragment,indexed,normals)); if(vertex.source.empty()) return pair;
    if(vertex.projected) { key.projected=vertex.projected; fragment=tev_cg(key); }
    pair={program(vertex.source,fragment.source),fragment.maps,vertex.uv,fragment.indirect,vertex.normal,vertex.color0,vertex.color1}; return pair;
}
void VitaGl::draw(const gx::DrawPacket& d) {
    const auto vertices=d.vertex_view(); const auto indices=d.index_view(); if(indices.empty() || gx::bloom_composite(d) || d.state->cull==3) return; const auto& u=*d.uniforms;
    if(vertices.size()>65535 || gx::has_texture_matrix_index(*d.state)) { ++stats_.skipped; return; }
    // the programs
    const bool indexed=d.state->descriptors[0]!=gx::Mode::none; const uint32_t row=d.transforms->current; bool normals=true;
    const auto loaded=[&](uint32_t r) { r&=31; for(uint32_t i=0;i<3;++i) if(!d.transforms->loaded_normal_rows[r+i]) return false; return true; };
    Mesh* mesh=nullptr;
    if(d.mesh) { mesh=&meshes_[d.mesh.get()]; if(!mesh->mesh) { mesh->mesh=d.mesh; for(const auto& v:vertices) mesh->rows|=uint64_t(1)<<(v.position_matrix&63); } }
    if(indexed) { uint64_t used=0; if(mesh) used=mesh->rows; else for(const auto& v:vertices) used|=uint64_t(1)<<(v.position_matrix&63); for(;used && normals;used&=used-1) normals=loaded(uint32_t(std::countr_zero(used))); } else normals=loaded(row);
    auto blend=d.blend; if(blend.mode==2) { constexpr uint8_t exact[8][2]={{0,0},{2,0},{3,0},{1,0},{0,3},{0,1},{3,3},{1,3}}; blend.source=blend.logic<8 ? exact[blend.logic][0] : 1; blend.destination=blend.logic<8 ? exact[blend.logic][1] : 0; blend.mode=1; }
    // GX can write a fixed alpha beside the blended color. The program writes it, unless the blending needs the draw's own alpha: then 0 is still possible in one pass.
    const bool fixed=(u.pixel[2]&256) && blend.alpha_write,needs_alpha=blend.mode==1 && ((blend.source&6)==4 || (blend.destination&6)==4),zero=fixed && needs_alpha && !(u.pixel[2]&255),second=fixed && needs_alpha && !zero;
    const Pair& pair=programs(d,indexed,normals,fixed && !needs_alpha); Program* p=pair.program; if(!p) { ++stats_.skipped; return; }
    // the vertices, with what the program reads
    static std::vector<float> data; static std::vector<uint16_t> small; size_t stride=3+(pair.normal ? 3 : 0)+pair.color0+pair.color1+indexed; for(int i=0;i<8;++i) stride+=(pair.uv>>i&1)*2;
    const auto pack=[&] {
        data.resize(stride*vertices.size()); float* to=data.data(); const auto put=[&](const float* from,int n) { for(int i=0;i<n;++i) *to++=from[i]; };
        for(const auto& v:vertices) {
            put(v.position.data(),3); if(pair.normal) put(v.normal.data(),3); if(pair.color0) *to++=std::bit_cast<float>(v.color[0]); if(pair.color1) *to++=std::bit_cast<float>(v.color[1]); if(indexed) *to++=v.position_matrix;
            for(uint32_t left=pair.uv;left;left&=left-1) put(v.texcoord[std::countr_zero(left)].data(),2);
        }
        small.assign(indices.begin(),indices.end());
    };
    const std::byte* base=nullptr;
    if(mesh) {
        const uint32_t uses=1u<<31|pair.uv|uint32_t(pair.normal)<<8|uint32_t(pair.color0)<<9|uint32_t(pair.color1)<<10|uint32_t(indexed)<<11; auto form=std::ranges::find(mesh->forms,uses,&Mesh::Form::uses);
        if(form==mesh->forms.end()) { pack(); form=mesh->forms.insert(form,{uses}); glGenBuffers(1,&form->vertices); glGenBuffers(1,&form->indices); glBindBuffer(GL_ARRAY_BUFFER,form->vertices); glBufferData(GL_ARRAY_BUFFER,data.size()*4,data.data(),GL_STATIC_DRAW);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,form->indices); glBufferData(GL_ELEMENT_ARRAY_BUFFER,small.size()*2,small.data(),GL_STATIC_DRAW); }
        glBindBuffer(GL_ARRAY_BUFFER,form->vertices); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,form->indices);
    } else { pack(); base=reinterpret_cast<const std::byte*>(data.data()); glBindBuffer(GL_ARRAY_BUFFER,0); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0); }   // vitaGL copies them into its ring
    glUseProgram(p->id); size_t at=0; const auto attribute=[&](int i,bool used,int size,GLenum type) {
        if(!used) { glDisableVertexAttribArray(i); return; } glEnableVertexAttribArray(i); glVertexAttribPointer(i,size,type,type==GL_UNSIGNED_BYTE,stride*4,base+at*4); at+=type==GL_FLOAT ? size : 1; };
    attribute(0,true,3,GL_FLOAT); attribute(1,pair.normal,3,GL_FLOAT); attribute(2,pair.color0,4,GL_UNSIGNED_BYTE); attribute(3,pair.color1,4,GL_UNSIGNED_BYTE); attribute(4,indexed,1,GL_FLOAT); for(int i=0;i<8;++i) attribute(5+i,pair.uv>>i&1,2,GL_FLOAT);
    // where it lands: one viewport for everything, the draw's own goes into the projection
    gx::Projection projection=d.transforms->projection; const auto fog=uc::fog_rows(u,projection); const auto v=d.state->viewport.value_or(std::array<float,6>{0,0,640,480,0,1}); const auto area=efb_viewport(v,efb_.width,efb_.height); const float w=efb_.width,h=efb_.height;
    const float sx=area.width/w,sy=area.height/h,tx=(2*area.x+area.width)/w-1,ty=(2*area.y+area.height)/h-1,near=v[4],depth=v[5]-v[4];
    for(int i=0;i<4;++i) { const float pw=projection[3][i]; projection[0][i]=projection[0][i]*sx+pw*tx; projection[1][i]=projection[1][i]*sy+pw*ty; projection[2][i]=2*(projection[2][i]*depth+pw*near)-pw; }   // GL's depth runs from -w to w
    int left=std::max(0,int(std::ceil(area.x-.5f))),top=std::max(0,int(std::ceil(area.y-.5f))),right=std::min(efb_.width,int(std::ceil(area.x+area.width-.5f))),bottom=std::min(efb_.height,int(std::ceil(area.y+area.height-.5f)));
    if(const auto& s=d.state->scissor) { left=std::max(left,(*s)[0]*efb_.width/640); top=std::max(top,(*s)[1]*efb_.height/480); right=std::min(right,((*s)[0]+(*s)[2])*efb_.width/640); bottom=std::min(bottom,((*s)[1]+(*s)[3])*efb_.height/480); }
    if(right<=left || bottom<=top) return;
    glViewport(0,0,efb_.width,efb_.height); glEnable(GL_SCISSOR_TEST); glScissor(left,top,right-left,bottom-top);
    // uniforms
    const auto rows=[&](int n,const float* data,int count) { const GLint l=p->at[n]; if(l>=0) glUniform4fv(l,count,data); }; const auto& t=*d.transforms;
    rows(Uniform::projection,projection[0].data(),4); if(p->at[Uniform::normal_rows]>=0) { std::array<std::array<float,4>,32> n{}; const uint32_t first=indexed ? 0 : row&31; for(uint32_t i=0;i<(indexed ? 32u : 3u) && first+i<t.normal_rows.size();++i) std::copy(t.normal_rows[first+i].begin(),t.normal_rows[first+i].end(),n[i].begin()); rows(Uniform::normal_rows,n[0].data(),indexed ? 32 : 3); }
    rows(Uniform::position_rows,t.position_rows[indexed ? 0 : row].data(),indexed ? 64 : 3); rows(Uniform::material,u.materials[0].data(),2); rows(Uniform::ambient,u.ambient[0].data(),2); rows(Uniform::texture_rows,u.tex_rows[0].data(),24); rows(Uniform::post_rows,u.post_rows[0].data(),24);
    if(p->at[Uniform::light_color]>=0) { std::array<std::array<float,4>,8> light[5]; for(int i=0;i<8;++i) { const auto& g=u.lights[i]; light[0][i]=g.color; for(auto& x:light[0][i]) x/=255; light[1][i]=g.cosine; light[2][i]=g.distance; light[3][i]=g.position; light[4][i]=g.direction; }
    for(int i=0;i<5;++i) rows(Uniform::light_color+i,light[i][0].data(),8); }
    if(const GLint l=p->at[Uniform::fog_rows]; l>=0) glUniform2fv(l,2,fog[0].data());
    rows(Uniform::reg,u.registers[0].data(),4); rows(Uniform::konst,u.konst[0].data(),4); if(p->at[Uniform::reg_low]>=0) { auto low=u.registers; for(auto& r:low) for(auto& x:r) x=float(int(std::floor(x*255+.5f))&255)/255; rows(Uniform::reg_low,low[0].data(),4); }
    if(const GLint l=p->at[Uniform::alpha_reference]; l>=0) glUniform2f(l,float(u.pixel[0]&255),float(u.pixel[0]>>8&255));
    if(const GLint l=p->at[Uniform::fog_offset]; l>=0) glUniform1f(l,fog_float(u.fog[3]&0xFFFFF));
    if(const GLint l=p->at[Uniform::fixed_alpha]; l>=0) glUniform1f(l,(u.pixel[2]&255)/255.f);
    if(const GLint l=p->at[Uniform::fog_color]; l>=0) glUniform3f(l,(u.fog[4]>>16&255)/255.f,(u.fog[4]>>8&255)/255.f,(u.fog[4]&255)/255.f);
    if(pair.indirect) {
        const auto r=indirect_rows(u); rows(Uniform::ind_matrix,r.matrix[0].data(),6); rows(Uniform::ind_scale,r.scale[0].data(),4); std::array<float,16> size; size.fill(1);
        for(int m=0;m<8;++m) if(const auto& t=m ? d.texture_maps[m-1] : d.texture; t && !t->levels.empty()) { size[m*2]=t->levels[0].width; size[m*2+1]=t->levels[0].height; }
        if(const GLint l=p->at[Uniform::map_size]; l>=0) glUniform2fv(l,8,size.data());
    }
    for(uint32_t m=0;m<8;++m) if(pair.maps>>m&1) {
        const auto& pixels=m ? d.texture_maps[m-1] : d.texture; const GLuint id=texture(pixels); glActiveTexture(GL_TEXTURE0+m); glBindTexture(GL_TEXTURE_2D,id);
        const uint32_t mode=d.texture_wrap[m]; const GLint wrap[]={GL_CLAMP_TO_EDGE,GL_REPEAT,GL_MIRRORED_REPEAT,GL_CLAMP_TO_EDGE}; const bool mips=(mode>>5&3) && pixels && !pixels->gpu_only && pixels->levels.size()>1,linear=mode&128;
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap[mode&3]); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap[mode>>2&3]); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,mode&16 ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,!mips ? (linear ? GL_LINEAR : GL_NEAREST) : (mode>>5&3)==2 ? (linear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR) : (linear ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST));
    }
    // fixed state
    constexpr GLenum sources[]={GL_ZERO,GL_ONE,GL_DST_COLOR,GL_ONE_MINUS_DST_COLOR,GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_DST_ALPHA,GL_ONE_MINUS_DST_ALPHA},destinations[]={GL_ZERO,GL_ONE,GL_SRC_COLOR,GL_ONE_MINUS_SRC_COLOR,GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_DST_ALPHA,GL_ONE_MINUS_DST_ALPHA};
    if(blend.mode) { glEnable(GL_BLEND); const GLenum from=blend.mode==3 ? GL_ONE : sources[blend.source&7],to=blend.mode==3 ? GL_ONE : destinations[blend.destination&7];
        glBlendFuncSeparate(from,to,zero ? GL_ZERO : fixed ? GL_ONE : from,fixed ? GL_ZERO : to); glBlendEquationSeparate(blend.mode==3 ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD,blend.mode==3 && !fixed ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD); } else glDisable(GL_BLEND);
    glColorMask(blend.color_write,blend.color_write,blend.color_write,blend.alpha_write && !second); if(second) ++stats_.alpha_passes;
    const uint32_t z=u.pixel[1]&31; if(z&1) { glEnable(GL_DEPTH_TEST); glDepthFunc(GL_NEVER+(z>>1&7)); } else glDisable(GL_DEPTH_TEST); glDepthMask((z&17)==17);
    if(blend.mode==1 && (z&17)==1) { glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(-2,-8); } else glDisable(GL_POLYGON_OFFSET_FILL);   // decal_bias.h
    if(d.state->cull) { glEnable(GL_CULL_FACE); glFrontFace(GL_CCW); glCullFace(d.state->cull==1 ? GL_BACK : GL_FRONT); } else glDisable(GL_CULL_FACE);   // Vulkan's clockwise in a picture that counts lines downwards
    glDrawElements(d.primitive>=0xA8 ? GL_LINES : GL_TRIANGLES,indices.size(),GL_UNSIGNED_SHORT,d.mesh ? nullptr : small.data()); ++stats_.draws; if(separate_draws) glFlush();
    if(const GLenum e=glGetError(); e!=GL_NO_ERROR && stats_.errors++<10) say_("GL error %X at a draw of %d vertices\n",unsigned(e),int(vertices.size()));
}
void VitaGl::render(const gx::FramePacket& packet) {
    glBindFramebuffer(GL_FRAMEBUFFER,efb_.frame); for(const auto& d:packet.draws) draw(d);
    if(const auto& c=packet.texture_copy) {
        const auto& pixels=*c->target; auto& kept=copied_[c->target.get()]; kept.pixels=c->target; auto& t=kept.target; if(!t.texture) t=target(pixels.levels[0].width,pixels.levels[0].height,false); ++stats_.copies;
        const auto& r=c->source; quad(efb_.texture,t,{r[0]/640.f,r[1]/480.f,r[2]/640.f,r[3]/480.f},int(pixels.channels),false);
    }
}
void VitaGl::release_unused() {
    std::erase_if(meshes_,[](const auto& m) { if(m.second.mesh.use_count()>1) return false; for(const auto& f:m.second.forms) { glDeleteBuffers(1,&f.vertices); glDeleteBuffers(1,&f.indices); } return true; });
    std::erase_if(textures_,[](const auto& t) { if(t.second.pixels.use_count()>1) return false; glDeleteTextures(1,&t.second.id); return true; });
    std::erase_if(copied_,[](const auto& c) { if(c.second.pixels.use_count()>1) return false; const Target& t=c.second.target; glDeleteFramebuffers(1,&t.frame); glDeleteTextures(1,&t.texture); return true; });
}
void VitaGl::show(int width,int height,const std::array<uint32_t,4>& r) { quad(efb_.texture,Target{0,0,width,height},{r[0]/640.f,r[1]/480.f,r[2]/640.f,r[3]/480.f},2,true); }
}
