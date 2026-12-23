// PS Vita: compiles the program of each material with the console's own shader compiler, draws random inputs with it and compares every pixel with GX's whole-number
// rules (reference.h). Materials: ux0:data/tev-check/materials.bin if it is there (103 words each: stages, 4 swap tables, 16 x {color, alpha, order, konst}, alpha compare, fog
// control, 32 floats that are not read), then random ones. Result: ux0:data/tev-check/log.txt
#include "reference.h"
#include <vitasdk.h>
#include <vitaGL.h>
#include <vitashark.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
unsigned int _newlib_heap_size_user=64*1024*1024;
// a compiler module next to the program is used when there is one (emulator); a package never holds one
extern "C" int __real_shark_init(const char*);
extern "C" int __wrap_shark_init(const char* path) { SceIoStat st; return __real_shark_init(sceIoGetstat("app0:libshacccg.suprx",&st)>=0 ? "app0:libshacccg.suprx" : path); }
namespace {
constexpr int N=32,kRandom=300;
void say(const char* f,...) { FILE* out=std::fopen("ux0:data/tev-check/log.txt","a"); if(!out) return; va_list a; va_start(a,f); std::vfprintf(out,f,a); va_end(a); std::fclose(out); }
GLuint compile(GLenum type,const std::string& text) { const GLuint s=glCreateShader(type); const char* t=text.c_str(); glShaderSource(s,1,&t,nullptr); glCompileShader(s); GLint ok=0; glGetShaderiv(s,GL_COMPILE_STATUS,&ok); if(ok) return s; glDeleteShader(s); return 0; }
std::string vertex(uint32_t coords,bool c0,bool c1,bool fog) {
    std::string s="void main(float2 position, float2 uv, float4 color0, float4 color1, float2 depth, ",b; uint32_t free=0; const auto n=[](uint32_t i) { return std::to_string(i); };
    for(uint32_t i=0;i<8;++i) if(coords>>i&1) { s+="float2 out v_uv"+n(i)+" : TEXCOORD"+n(i)+", "; b+=" v_uv"+n(i)+"=uv+float2("+n(i*5)+".0/32.0,"+n(i*3)+".0/32.0);"; free=i+1; }
    if(c0) { s+="float4 out v_color0 : COLOR0, "; b+=" v_color0=color0;"; } if(c1) { s+="float4 out v_color1 : COLOR1, "; b+=" v_color1=color1;"; } if(fog) { s+="float2 out v_fog : TEXCOORD"+n(free)+", "; b+=" v_fog=depth;"; }
    return s+"float4 out v_position : POSITION) {"+b+" v_position=float4(position,0.5,1.0); }";
}
struct Corner { float position[2],uv[2],color0[4],color1[4],depth[2]; };
}
int main() {
    sceIoMkdir("ux0:data/tev-check",0777); sceIoRemove("ux0:data/tev-check/log.txt");
    vglInitExtended(0,960,544,16*1024*1024,SCE_GXM_MULTISAMPLE_NONE); shark_install_log_cb([](const char* m,shark_log_level l,int line) { if(l==SHARK_LOG_ERROR) say("compiler, line %d: %s\n",line,m); });
    std::vector<uc::TevCgKey> keys; size_t recorded=0;
    if(FILE* f=std::fopen("ux0:data/tev-check/materials.bin","rb")) { uint32_t w[103]; while(std::fread(w,4,103,f)==103) { uc::TevCgKey k; k.material.stages=w[0]; for(int s=0;s<4;++s) k.material.swaps[s]=w[1+s]; for(int s=0;s<16;++s) k.material.stage[s]={w[5+s*4],w[6+s*4],w[7+s*4],w[8+s*4],0}; k.alpha=w[69]; k.fog=w[70]; keys.push_back(k); } std::fclose(f); recorded=keys.size(); }
    std::mt19937 rng(20261223); const auto pick=[&](uint32_t n) { return uint32_t(rng()%n); }; const auto unit=[&] { return float(pick(256))/255.f; };
    for(int i=0;i<kRandom;++i) keys.push_back(tev_check::random_material(rng));
    std::vector<uint8_t> pixels[8]; GLuint textures[8]; glGenTextures(8,textures);
    for(int t=0;t<8;++t) { pixels[t].resize(N*N*4); for(auto& p:pixels[t]) p=pick(8) ? pick(256) : pick(2)*255; glActiveTexture(GL_TEXTURE0+t); glBindTexture(GL_TEXTURE_2D,textures[t]); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,N,N,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels[t].data());
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT); glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT); }
    GLuint target,fb; glGenTextures(1,&target); glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D,target); glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,N,N,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr); glGenFramebuffers(1,&fb); glBindFramebuffer(GL_FRAMEBUFFER,fb); glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,target,0); glBindTexture(GL_TEXTURE_2D,textures[0]);
    glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
    // draws the square and reads it back; false: the program did not compile
    const auto draw=[&](const std::string& v,const std::string& f,const tev_check::Inputs* in,const uc::TevCgKey* key,const Corner* corners,std::vector<uint8_t>& read) {
        const GLuint vs=compile(GL_CG_VERTEX_SHADER_EXT,v),fs=vs ? compile(GL_CG_FRAGMENT_SHADER_EXT,f) : 0; if(!fs) return false; const GLuint p=glCreateProgram(); glAttachShader(p,vs); glAttachShader(p,fs);
        const char* names[]={"position","uv","color0","color1","depth"}; for(int i=0;i<5;++i) glBindAttribLocation(p,i,names[i]); glLinkProgram(p); glUseProgram(p);
        if(in) { const auto rows=[&](const char* n,const std::array<tev_check::Pixel,4>& r) { const GLint l=glGetUniformLocation(p,n); if(l>=0) glUniform4fv(l,4,r[0].data()); }; rows("reg",in->registers); auto low=in->registers; for(auto& r:low) for(auto& x:r) x=tev_check::byte(x)/255.f; rows("reg_low",low); rows("konst",in->konst);
            GLint l=glGetUniformLocation(p,"alpha_reference"); if(l>=0) glUniform2f(l,float(key->alpha&255),float(key->alpha>>8&255)); l=glGetUniformLocation(p,"fixed_alpha"); if(l>=0) glUniform1f(l,in->fixed_alpha); l=glGetUniformLocation(p,"fog_offset"); if(l>=0) glUniform1f(l,in->fog_offset); l=glGetUniformLocation(p,"fog_color"); if(l>=0) glUniform3f(l,in->fog_color[0],in->fog_color[1],in->fog_color[2]);
            for(int i=0;i<8;++i) { l=glGetUniformLocation(p,("map"+std::to_string(i)).c_str()); if(l>=0) glUniform1i(l,i); } }
        glViewport(0,0,N,N); glClearColor(77/255.f,133/255.f,201/255.f,9/255.f); glClear(GL_COLOR_BUFFER_BIT); const int sizes[]={2,2,4,4,2}; size_t at=0; for(int i=0;i<5;++i) { glEnableVertexAttribArray(i); glVertexAttribPointer(i,sizes[i],GL_FLOAT,GL_FALSE,sizeof(Corner),reinterpret_cast<const uint8_t*>(corners)+at); at+=sizes[i]*4; }
        glDrawArrays(GL_TRIANGLE_STRIP,0,4); glFinish(); read.assign(N*N*4,0); glReadPixels(0,0,N,N,GL_RGBA,GL_UNSIGNED_BYTE,read.data()); glDeleteProgram(p); glDeleteShader(vs); glDeleteShader(fs); return true;
    };
    Corner corners[4]{}; for(int i=0;i<4;++i) { corners[i].position[0]=i&1 ? 1 : -1; corners[i].position[1]=i&2 ? 1 : -1; corners[i].uv[0]=i&1; corners[i].uv[1]=i>>1; }
    std::vector<uint8_t> where,read; if(!draw(vertex(1,false,false,false),"float4 main(float2 v : TEXCOORD0) : COLOR { return float4((floor(v*32.0)*8.0+4.0)/255.0,0.0,1.0); }",nullptr,nullptr,corners,where)) { say("no compiler\n"); sceKernelExitProcess(1); }
    for(int i=0;i<N*N;++i) { where[i*4]/=8; where[i*4+1]/=8; } std::vector<int> seen(N*N); for(int i=0;i<N*N;++i) ++seen[where[i*4]+where[i*4+1]*N]; bool pixels_work=true; for(int n:seen) if(n!=1) pixels_work=false;
    if(!pixels_work) say("drawn pixels cannot be read back here (an emulator may not support it): only checks that the programs compile\n");
    if(!pixels_work) {
        int bad=0; for(size_t k=0;k<keys.size();++k) { const auto cg=uc::tev_cg(keys[k]); const GLuint v=compile(GL_CG_VERTEX_SHADER_EXT,vertex(cg.coords,cg.color0,cg.color1,cg.fog)),f=compile(GL_CG_FRAGMENT_SHADER_EXT,cg.source); if(!v||!f) { ++bad; say("material %d did not compile\n%s\n",int(k),cg.source.c_str()); } if(v) glDeleteShader(v); if(f) glDeleteShader(f); }
        say("%d recorded and %d random materials, %d do not compile\n",int(recorded),kRandom,bad); bad=0;
        // vertex programs, and the fragment programs that go with their projected coordinates
        constexpr int kVertices=200; std::mt19937 shape(5),values(6); size_t longest=0;
        for(int i=0;i<kVertices;++i) {
            const auto setup=tev_check::random_setup(shape,values); auto key=i%2 ? tev_check::random_moving(rng) : tev_check::random_material(rng); const auto plain=uc::tev_cg(key); const auto v=uc::vertex_cg(uc::vertex_cg_key(setup.uniforms,plain,i%2,true)); key.projected=v.projected; const auto f=uc::tev_cg(key); longest=std::max(longest,v.source.size());
            const GLuint vs=compile(GL_CG_VERTEX_SHADER_EXT,v.source),fs=compile(GL_CG_FRAGMENT_SHADER_EXT,f.source); if(!vs||!fs) { ++bad; say("pair %d did not compile\n%s\n%s\n",i,v.source.c_str(),f.source.c_str()); }
            else { const GLuint p=glCreateProgram(); glAttachShader(p,vs); glAttachShader(p,fs); glLinkProgram(p); GLint ok=0; glGetProgramiv(p,GL_LINK_STATUS,&ok); if(!ok) { ++bad; say("pair %d did not link\n",i); } glDeleteProgram(p); }
            if(vs) glDeleteShader(vs); if(fs) glDeleteShader(fs);
        }
        say("%d random vertex and fragment programs, %d do not compile or link; longest vertex source %d\nend\n",kVertices,bad,int(longest)); sceKernelExitProcess(0);
    }
    int histogram[5]={},failed=0,wrong=0; uint64_t compared=0;
    for(size_t k=0;k<keys.size();++k) {
        const auto& key=keys[k]; const auto cg=uc::tev_cg(key); tev_check::Inputs in; const bool outside=k%2;
        for(auto& r:in.registers) for(auto& x:r) x=outside ? (int(pick(2048))-1024)/255.f : unit();
        for(auto& r:in.konst) for(auto& x:r) x=unit();
        in.fog_offset=pick(2)*.1f; in.fixed_alpha=unit(); for(auto& x:in.fog_color) x=unit();
        float base[10],dx[10],dy[10]; for(int i=0;i<10;++i) { base[i]=unit()*.4f; dx[i]=unit()*.3f; dy[i]=unit()*.3f; } const float den=1+unit(); for(int i=0;i<4;++i) { const auto at=[&](int l) { return base[l]+dx[l]*(i&1)+dy[l]*(i>>1); }; for(int l=0;l<4;++l) { corners[i].color0[l]=at(l); corners[i].color1[l]=at(4+l); } corners[i].depth[0]=at(8)*1.4f*den; corners[i].depth[1]=den; }
        if(cg.source.empty() || !draw(vertex(cg.coords,cg.color0,cg.color1,cg.fog),cg.source,&in,&key,corners,read)) { say("material %d did not compile\n%s\n",int(k),cg.source.c_str()); ++failed; continue; }
        int worst=0,bad=0,close=0; for(int i=0;i<N*N;++i) {
            const int x=where[i*4],y=where[i*4+1]; const auto at=[&](int l) { return base[l]+dx[l]*(x+.5f)/N+dy[l]*(y+.5f)/N; }; for(int l=0;l<4;++l) { in.color[0][l]=at(l); in.color[1][l]=at(4+l); } in.fog_depth=at(8)*1.4f;
            for(int m=0;m<8;++m) for(int c=0;c<8;++c) { const int u=(x+c*5)%N,v=(y+c*3)%N; for(int l=0;l<4;++l) in.texel[m][c][l]=pixels[m][(u+v*N)*4+l]/255.f; }
            const uint8_t* q=&read[i*4]; const bool cleared=q[0]==77&&q[1]==133&&q[2]==201&&q[3]==9; std::optional<tev_check::Pixel> got; if(!cleared) got=tev_check::Pixel{q[0]/255.f,q[1]/255.f,q[2]/255.f,q[3]/255.f};
            const auto j=tev_check::judge(key,in,got,true); if(!j.judged) { ++close; continue; } ++compared; worst=std::max(worst,j.difference); if(j.difference>4) ++bad;
        }
        ++histogram[worst<=1 ? 0 : worst<=2 ? 1 : worst<=4 ? 2 : worst<=8 ? 3 : 4]; if(bad) { ++wrong; if(wrong<=12) say("material %d (%s): %d pixels differ, by up to %d; %d too close to judge\n%s\n",int(k),k<recorded ? "recorded" : "random",bad,worst,close,cg.source.c_str()); }
    }
    say("%d recorded and %d random materials, %u pixels compared. Largest difference of a material 0-1: %d, 2: %d, 3-4: %d, 5-8: %d, more: %d. Not compiled %d\n",int(recorded),kRandom,unsigned(compared),histogram[0],histogram[1],histogram[2],histogram[3],histogram[4],failed);
    say("end\n"); sceKernelExitProcess(0);
}
