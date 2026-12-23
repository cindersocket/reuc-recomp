#pragma once
#include "tev_cg.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <random>
// GX's rules for one pixel in whole numbers, as in renderer/shaders/tev.slang and smoke.slang.
namespace tev_check {
using Pixel=std::array<float,4>;
struct Inputs { std::array<std::array<Pixel,8>,8> texel; std::array<Pixel,2> color; std::array<Pixel,4> registers,konst; float fog_depth=0,fog_offset=0,fixed_alpha=0; std::array<float,3> fog_color{};
    bool moving=false; std::array<std::array<float,2>,8> uv{},size{}; std::array<uint32_t,12> indirect{}; };   // moving: indirect texturing, so textures are read at real coordinates (wave) and not from texel
inline int byte(float v) { return int(std::floor(v*255.f+.5f))&255; }
// A smooth texture without an edge: a small error of the coordinate stays a small error of the color
inline Pixel wave(uint32_t map,float u,float v,const std::array<float,2>& size) { Pixel p; const float x=u*size[0]/64*6.2831853f,y=v*size[1]/64*6.2831853f; for(int l=0;l<4;++l) p[l]=.5f+.25f*std::sin(x*float(1+l%2)+float(map+l))+.25f*std::sin(y+float(l*2+map)); return p; }
// indirectCoord of tev.slang in whole numbers. nudge: 1/128 texels added to what is read from a coordinate (see judge)
inline std::array<float,2> move(const gx::TevMaterial& m,const Inputs& in,uint32_t command,uint32_t map,uint32_t coord,bool copy,std::array<int64_t,2>& previous,int nudge) {
    const auto whole=[&](uint32_t c,uint32_t t,int l) { return int64_t(std::floor(double(in.uv[c][l])*in.size[t][l]*128))+nudge; }; const std::array<int64_t,2> at{whole(coord,map,0),whole(coord,map,1)};
    const uint32_t which=command&3,format=command>>2&3,matrix=command>>9&15,from=m.indirect_order>>(which*6)&7,from_coord=m.indirect_order>>(which*6+3)&7,scale=in.indirect[10+which/2]>>(which%2*8);
    std::array<float,2> read; for(int l=0;l<2;++l) read[l]=(float(whole(from_coord,from,l)>>(scale>>(l*4)&15))+.5f)/(in.size[from][l]*128); const Pixel t=wave(from,read[0],read[1],in.size[from]);
    std::array<int64_t,3> o{byte(t[3]),byte(t[2]),byte(t[1])}; for(int l=0;l<3;++l) { if(format) o[l]>>=2+format; if(command>>(4+l)&1) o[l]+=format ? 1 : -128; }
    std::array<int64_t,2> shift{}; if(const uint32_t id=matrix&3) {
        const uint32_t* w=&in.indirect[(id-1)*3]; const int right=17-int((w[0]>>22&3)|(w[1]>>22&3)<<2|(w[2]>>22&3)<<4); const auto lane=[](uint32_t v) { v&=2047; return int64_t(v)-(v&1024 ? 2048 : 0); };
        for(int l=0;l<2;++l) { int64_t v; if(matrix<4) { v=0; for(int c=0;c<3;++c) v+=lane(w[c]>>(l*11))*o[c]; v>>=3; } else v=(at[l]*o[matrix<8 ? 0 : 1])>>8; shift[l]=right>=0 ? v>>right : v*(int64_t(1)<<-right); }
    }
    std::array<float,2> out; for(int l=0;l<2;++l) { const uint32_t mode=command>>(13+l*3)&7; int64_t v=mode==0 ? at[l] : mode<6 ? at[l]&(0xFFFE>>mode) : 0; v+=shift[l]; if(command>>20&1) v+=previous[l]; previous[l]=v; out[l]=(float(v)+.5f)/(in.size[map][l]*128); if(copy) out[l]=1-std::abs(1-std::abs(out[l])); }
    return out;
}
inline float combine(float af,float bf,float cf,float df,uint32_t env,int step=0) {
    const int a=byte(af),b=byte(bf); int c=byte(cf); const int d=std::clamp(int(std::floor(df*255.f+.5f)),-1024,1023); c+=c>>7;
    const int lerp=a*(256-c)+b*c; const uint32_t bias=env>>16&3,scale=env>>20&3; int v=(d*256)+(env>>18&1 ? -lerp : lerp)+(bias==1 ? 128*256 : bias==2 ? -128*256 : 0);
    if(scale==1) v*=2; else if(scale==2) v*=4; else if(scale==3) v>>=1;
    return float(((v+128)>>8)+step)/255.f;
}
inline uint32_t packed(const std::array<float,3>& v,uint32_t mode) { uint32_t r=byte(v[0]); if(mode>=1) r|=byte(v[1])<<8; if(mode>=2) r|=byte(v[2])<<16; return r; }
inline float limit(float v,uint32_t env) { return env>>19&1 ? std::clamp(v,0.f,1.f) : std::clamp(v,-4.f,4.f); }
inline bool compare(uint32_t v,uint32_t r,uint32_t op) { switch(op) { case 0: return false; case 1: return v<r; case 2: return v==r; case 3: return v<=r; case 4: return v>r; case 5: return v!=r; case 6: return v>=r; default: return true; } }
// The pixel, or nothing when the alpha test drops it. color_step, alpha_step: every stage's result is off by that many steps (see judge)
inline std::optional<Pixel> evaluate(const uc::TevCgKey& key,const Inputs& in,int color_step=0,int alpha_step=0,int nudge=0) {
    std::array<int64_t,2> previous{}; auto r=in.registers; Pixel result{}; const auto& m=key.material;
    for(uint32_t i=0;i<m.stages;++i) {
        const auto& s=m.stage[i]; Pixel tex{1,1,1,1},ras{}; if(s.order&64) { const uint32_t map=s.order&7,coord=s.order>>3&7; if(!in.moving) tex=in.texel[map][coord]; else { auto at=in.uv[coord]; if(s.indirect) at=move(m,in,s.indirect,map,coord,key.copies>>map&1,previous,nudge); tex=wave(map,at[0],at[1],in.size[map]); } } const uint32_t channel=s.order>>7&7; if(channel<2) ras=in.color[channel];
        const auto swap=[&](Pixel v,uint32_t table) { const uint32_t b=m.swaps[table]; return Pixel{v[b&3],v[b>>2&3],v[b>>4&3],v[b>>6&3]}; }; tex=swap(tex,s.alpha>>2&3); ras=swap(ras,s.alpha&3);
        const uint32_t kc=s.konst&31,ka=s.konst>>5&31;
        const auto color=[&](uint32_t n) -> std::array<float,3> {
            const auto one=[](float v) { return std::array<float,3>{v,v,v}; }; const auto rgb=[](const Pixel& p) { return std::array<float,3>{p[0],p[1],p[2]}; };
            if(n<8) return n&1 ? one(r[n/2][3]) : rgb(r[n/2]);
            switch(n) { case 8: return rgb(tex); case 9: return one(tex[3]); case 10: return rgb(ras); case 11: return one(ras[3]); case 12: return one(1); case 13: return one(.5f);
            case 14: return kc<8 ? one((8-kc)/8.f) : kc>=12&&kc<16 ? rgb(in.konst[kc-12]) : kc>=16 ? one(in.konst[(kc-16)&3][(kc-16)>>2]) : one(0); default: return one(0); } };
        const auto alpha=[&](uint32_t n) { return n<4 ? r[n][3] : n==4 ? tex[3] : n==5 ? ras[3] : n==6 ? (ka<8 ? (8-ka)/8.f : ka>=16 ? in.konst[(ka-16)&3][(ka-16)>>2] : 0.f) : 0.f; };
        const auto a=color(s.color>>12&15),b=color(s.color>>8&15),c=color(s.color>>4&15),d=color(s.color&15); const float aa=alpha(s.alpha>>13&7),ab=alpha(s.alpha>>10&7),ac=alpha(s.alpha>>7&7),ad=alpha(s.alpha>>4&7);
        std::array<float,3> rgb; const bool equal=s.color>>18&1,equal_alpha=s.alpha>>18&1; const uint32_t mode=s.color>>20&3,mode_alpha=s.alpha>>20&3;
        for(int l=0;l<3;++l) rgb[l]=limit((s.color>>16&3)!=3 ? combine(a[l],b[l],c[l],d[l],s.color,color_step) : d[l]+((mode==3 ? (equal ? byte(a[l])==byte(b[l]) : byte(a[l])>byte(b[l])) : (equal ? packed(a,mode)==packed(b,mode) : packed(a,mode)>packed(b,mode))) ? c[l] : 0),s.color);
        const uint32_t qa=mode_alpha==3 ? byte(aa) : packed(a,mode_alpha),qb=mode_alpha==3 ? byte(ab) : packed(b,mode_alpha);
        const float al=limit((s.alpha>>16&3)!=3 ? combine(aa,ab,ac,ad,s.alpha,alpha_step) : ad+((equal_alpha ? qa==qb : qa>qb) ? ac : 0),s.alpha);
        auto& to=r[s.color>>22&3]; to[0]=rgb[0]; to[1]=rgb[1]; to[2]=rgb[2]; r[s.alpha>>22&3][3]=al; result={to[0],to[1],to[2],r[s.alpha>>22&3][3]};
    }
    const uint32_t w=key.alpha,alpha=uint32_t(std::floor(std::clamp(result[3],0.f,1.f)*255+.5f));
    const bool x=compare(alpha,w&255,w>>16&7),y=compare(alpha,w>>8&255,w>>19&7); const uint32_t logic=w>>22&3; if(!(logic==0 ? x&&y : logic==1 ? x||y : logic==2 ? x!=y : x==y)) return std::nullopt;
    for(auto& v:result) v=std::clamp(v,0.f,1.f);
    if(const uint32_t curve=key.fog>>21&7) { float f=std::clamp(in.fog_depth-in.fog_offset,0.f,1.f); if(curve==4) f=1-std::exp2(-8*f); else if(curve==5) f=1-std::exp2(-8*f*f); else if(curve==6) f=std::exp2(-8*(1-f)); else if(curve==7) f=std::exp2(-8*(1-f)*(1-f));
        const int amount=int(std::floor(f*256+.5f)); for(int l=0;l<3;++l) result[l]=float((byte(result[l])*(256-amount)+int(in.fog_color[l]*255+.5f)*amount)>>8)/255.f; }
    if(key.fixed_alpha) result[3]=in.fixed_alpha;
    return result;
}
// A material that the game could set up: everything but indirect texturing
inline uc::TevCgKey random_material(std::mt19937& rng) {
    const auto pick=[&](uint32_t n) { return uint32_t(rng()%n); };
    uc::TevCgKey k; k.material.stages=1+pick(5); for(auto& s:k.material.swaps) s=pick(3) ? 0xE4 : pick(256);
    for(uint32_t s=0;s<k.material.stages;++s) {
        auto& t=k.material.stage[s]; const uint32_t clamped=pick(4) ? 1u<<19 : 0;
        const auto env=[&] { const uint32_t bias=pick(5) ? pick(3) : 3; uint32_t e=bias<<16|clamped; e|=pick(2)<<18; e|=pick(4)<<20; if(pick(2)) e|=pick(4)<<22; return e; };
        const auto konst=[&](uint32_t first) { const uint32_t v=pick(8+32-first); return v<8 ? v : v-8+first; };
        t.color=pick(65536); t.color|=env(); t.alpha=pick(65536); t.alpha|=env(); t.order=pick(64); if(pick(5)) t.order|=64; t.order|=(pick(4) ? pick(2) : 7)<<7; t.konst=konst(12); t.konst|=konst(16)<<5;
    }
    if(pick(3)==0) k.alpha=pick(1u<<24);
    constexpr uint32_t curves[]={2,4,5,6,7}; if(pick(2)) k.fog=curves[pick(5)]<<21; k.fixed_alpha=pick(4)==0;
    return k;
}
// The same with indirect stages, and the constants that go with them
inline uc::TevCgKey random_moving(std::mt19937& rng) {
    const auto pick=[&](uint32_t n) { return uint32_t(rng()%n); }; auto k=random_material(rng); k.material.indirect_order=pick(1u<<24); k.copies=pick(4) ? 0 : pick(256); constexpr uint32_t matrices[]={0,1,2,3,5,6,7,9,10,11};
    for(uint32_t s=0;s<k.material.stages;++s) if(s==0 || pick(2)) { auto& t=k.material.stage[s]; t.order|=64; const auto wrap=[&] { return pick(3) ? 0 : pick(8); }; t.indirect=pick(4)|pick(4)<<2|pick(8)<<4|matrices[pick(3) ? 1+pick(3) : pick(10)]<<9|wrap()<<13|wrap()<<16|uint32_t(pick(3)==0)<<20; }
    return k;
}
inline void random_movement(std::mt19937& rng,Inputs& in) {
    const auto pick=[&](uint32_t n) { return uint32_t(rng()%n); }; in.moving=true; for(auto& u:in.uv) for(auto& v:u) v=float(int(pick(4001))-2000)/1000; for(auto& s:in.size) for(auto& v:s) v=float(16u<<pick(5));
    for(int m=0;m<3;++m) { const uint32_t exponent=11+pick(8); for(int w=0;w<3;++w) in.indirect[m*3+w]=pick(1u<<22)|(exponent>>(w*2)&3)<<22; } for(int i=10;i<12;++i) in.indirect[i]=pick(5)|pick(5)<<4|pick(5)<<8|pick(5)<<12;
}
struct Judged { bool judged=false; int difference=0; };
// Compares a pixel (nothing: dropped) with the exact one. A program in floats does not round after each stage, so it may be one step beside the exact value there and
// take the other side of a compare, the alpha test or a wrap. Not judged: a pixel whose exact result changes a lot when all stages are off by one step.
// `inputs`: the interpolated colors are only known to one step (console).
inline Judged judge(const uc::TevCgKey& key,const Inputs& in,const std::optional<Pixel>& got,bool inputs=false) {
    const auto exact=evaluate(key,in); int spread=0;
    for(int color=-1;color<=1;++color) for(int alpha=-1;alpha<=1;++alpha) for(int input=inputs ? -1 : 0;input<=(inputs ? 1 : 0);++input) {
        auto other=in; if(input) for(auto& c:other.color) for(auto& v:c) v=std::clamp(v+input/255.f,0.f,1.f);
        for(int nudge=in.moving ? -1 : 0;nudge<=(in.moving ? 1 : 0);++nudge) {
        const auto b=evaluate(key,other,color,alpha,nudge); if(b.has_value()!=exact.has_value()) return {}; if(b) for(int l=0;l<4;++l) spread=std::max(spread,std::abs(byte((*b)[l])-byte((*exact)[l])));
        }
    }
    if(spread>24) return {};
    if(got.has_value()!=exact.has_value()) return {true,255};
    if(!got) return {true,0};
    int d=0; for(int l=0;l<4;++l) d=std::max(d,std::abs(byte(std::clamp((*got)[l],0.f,1.f))-byte((*exact)[l]))); return {true,std::max(0,d-spread)};
}

// ---- vertices ----
struct VertexInputs { std::array<float,3> position{},normal{}; std::array<std::array<float,2>,8> uv{}; std::array<Pixel,2> color{}; uint32_t row=0; };
struct VertexSetup { gx::DrawUniform uniforms; gx::Projection projection{}; std::array<Pixel,64> positions{}; std::array<Pixel,32> normals{}; };
struct VertexResult { std::array<double,4> position{}; std::array<Pixel,2> color{}; std::array<std::array<double,3>,8> uv{}; double fog=0; };   // fog: the value that the offset is taken from
inline Pixel light_channel(const VertexSetup& s,uint32_t c,uint32_t lane_control,const Pixel& base,const std::array<double,3>& at,const std::array<double,3>& n) {
    const auto& u=s.uniforms; const auto dot=[](const auto& a,const auto& b) { return double(a[0])*b[0]+double(a[1])*b[1]+double(a[2])*b[2]; }; const uint32_t control=lane_control; Pixel out{};
    std::array<int,4> material,energy; for(int l=0;l<4;++l) { material[l]=byte(control&1 ? base[l] : u.materials[c][l]); energy[l]=byte(control&64 ? base[l] : u.ambient[c][l]); }
    if(!(control&2)) { for(int l=0;l<4;++l) out[l]=material[l]/255.f; return out; }
    const uint32_t diffuse=control>>7&3,attenuation=control>>9&3,mask=(control>>2&15)|(control>>7&240);
    for(int i=0;i<8;++i) if(mask>>i&1) {
        const auto& g=u.lights[i]; std::array<double,3> d; for(int l=0;l<3;++l) d[l]=g.position[l]-at[l]; const double squared=dot(d,d),distance=std::sqrt(squared); if(distance>0) for(auto& v:d) v/=distance; else d=n;
        double strength=1; const auto ratio=[](double a,double b) { return b>0 ? std::max(0.0,a)/b : 0.0; };
        if(attenuation==1) { const double angle=dot(n,d)<0 ? 0 : std::max(0.0,dot(n,g.direction)); const std::array<double,3> powers{1,angle,angle*angle}; double below=dot(g.distance,powers); const double size=std::sqrt(dot(g.distance,g.distance)); if(diffuse && size>0) below/=size; strength=ratio(dot(g.cosine,powers),below); }
        else if(attenuation==3) { const double angle=std::max(0.0,dot(d,g.direction)); strength=ratio(dot(g.cosine,std::array<double,3>{1,angle,angle*angle}),dot(g.distance,std::array<double,3>{1,distance,squared})); }
        if(diffuse) { const double cosine=dot(d,n); strength*=diffuse==2 ? std::max(0.0,cosine) : cosine; }
        for(int l=0;l<4;++l) energy[l]+=int(std::floor(std::clamp(g.color[l]*strength,-1e6,1e6)+.5));
    }
    for(int l=0;l<4;++l) { const int e=std::clamp(energy[l],0,255); out[l]=((material[l]*(e+(e>>7)))>>8)/255.f; } return out;
}
inline VertexResult transform(const VertexSetup& s,const VertexInputs& v) {
    VertexResult r; const auto& u=s.uniforms; std::array<double,4> e{0,0,0,1}; for(int i=0;i<3;++i) e[i]=double(s.positions[v.row+i][0])*v.position[0]+double(s.positions[v.row+i][1])*v.position[1]+double(s.positions[v.row+i][2])*v.position[2]+s.positions[v.row+i][3];
    for(int i=0;i<4;++i) for(int l=0;l<4;++l) r.position[i]+=s.projection[i][l]*e[l];
    std::array<double,3> n{}; double size=0; for(int i=0;i<3;++i) { const auto& m=s.normals[(v.row&31)+i]; n[i]=double(m[0])*v.normal[0]+double(m[1])*v.normal[1]+double(m[2])*v.normal[2]; size+=n[i]*n[i]; } if(size>0) for(auto& x:n) x/=std::sqrt(size);
    for(uint32_t c=0;c<2;++c) if(c<u.pixel[3]) { const std::array<double,3> at{e[0],e[1],e[2]}; r.color[c]=light_channel(s,c,u.channels[c],v.color[c],at,n); r.color[c][3]=light_channel(s,c,u.channels[c+2],v.color[c],at,n)[3]; }
    for(int i=0;i<8;++i) {
        const uint32_t gen=u.tex_gens[i],source=gen>>7&31; std::array<double,4> x{0,0,1,1}; for(int l=0;l<3;++l) if(source<2) x[l]=source ? v.normal[l] : v.position[l]; if(source>=5 && source<=12) { x[0]=v.uv[source-5][0]; x[1]=v.uv[source-5][1]; } if(!(gen&4)) x[2]=1;
        const auto times=[](const Pixel& m,const std::array<double,4>& a) { return m[0]*a[0]+m[1]*a[1]+m[2]*a[2]+m[3]*a[3]; }; std::array<double,4> t{times(u.tex_rows[i*3],x),times(u.tex_rows[i*3+1],x),gen&2 ? times(u.tex_rows[i*3+2],x) : 1,1};
        const double length=std::sqrt(t[0]*t[0]+t[1]*t[1]+t[2]*t[2]); if((u.tex_posts[i]&256) && length>0) for(int l=0;l<3;++l) t[l]/=length; for(int l=0;l<3;++l) r.uv[i][l]=times(u.post_rows[i*3+l],t);
    }
    const uint32_t f=u.fog[0]; const double a=std::ldexp((f>>19&1 ? -1 : 1)*(1+(f&2047)/2048.0),int(f>>11&255)-127),z=r.position[2]/r.position[3]*16777215.0;
    r.fog=u.fog[3]>>20&1 ? a*z/16777216.0 : a*16777216.0/(double(int32_t(u.fog[1]))-std::ldexp(z,-int(u.fog[2]&31))); return r;
}
// Matrices, lights, texture coordinate generators and channels as a game could set them. Everything in front of the camera.
inline VertexSetup random_setup(std::mt19937& shape,std::mt19937& values) {   // shape: what the program depends on
    const auto pick=[&](uint32_t n) { return uint32_t(shape()%n); }; const auto real=[&](float a,float b) { return a+(b-a)*float(values()%100001)/100000.f; }; const auto unit=[&] { return float(values()%256)/255.f; };
    VertexSetup s; auto& u=s.uniforms; const bool ortho=pick(4)==0; const float near=1,far=1000;
    s.projection[0][0]=real(.5f,2); s.projection[1][1]=real(-2,-.5f); if(ortho) { s.projection[2]={0,0,-1/(far-near),-near/(far-near)}; s.projection[3][3]=1; } else { s.projection[0][2]=real(-.1f,.1f); s.projection[2]={0,0,-far/(far-near),-far*near/(far-near)}; s.projection[3][2]=-1; }
    for(int m=0;m<62;m+=3) for(int i=0;i<3 && m+i<64;++i) { for(int l=0;l<3;++l) s.positions[m+i][l]=real(-1,1); s.positions[m+i][3]=i==2 ? real(-300,-20) : real(-20,20); } for(auto& n:s.normals) n={real(-1,1),real(-1,1),real(-1,1),0};
    u.pixel[3]=pick(8) ? 1+pick(2) : 0; for(int c=0;c<4;++c) { uint32_t x=c>=2 && pick(2) ? u.channels[c-2] : pick(2)|(pick(3) ? 2 : 0)|pick(2)<<6|pick(3)<<7|pick(4)<<9; if(x==0 || c<2) { for(int l=0;l<8;++l) if(pick(3)==0) x|=1u<<(l<4 ? 2+l : 7+l); } u.channels[c]=x; }
    for(auto& m:u.materials) for(auto& v:m) v=unit(); for(auto& m:u.ambient) for(auto& v:m) v=unit()*.5f;
    for(auto& g:u.lights) { for(auto& v:g.color) v=float(values()%256); for(int l=0;l<3;++l) { g.position[l]=real(-200,200); g.cosine[l]=real(-.3f,1); g.distance[l]=l ? real(0,l==1 ? .02f : .0002f) : real(.2f,1); g.direction[l]=real(-1,1); } float size=0; for(int l=0;l<3;++l) size+=g.direction[l]*g.direction[l]; for(int l=0;l<3;++l) g.direction[l]/=std::sqrt(size)+1e-6f; }
    for(int i=0;i<8;++i) { constexpr uint32_t sources[]={0,1,5,6,7,8,9,10,11,12}; u.tex_gens[i]=sources[pick(10)]<<7|pick(2)<<2|(pick(3)==0)<<1; u.tex_posts[i]=(pick(4)==0)<<8; const uint32_t post=pick(3);
        for(int row=0;row<3;++row) for(int l=0;l<4;++l) { u.tex_rows[i*3+row][l]=real(-1,1)+(row==2 && l==3 ? 40 : 0); u.post_rows[i*3+row][l]=post==0 || (post==1 && row==2) ? float(row==l) : real(-1,1)+(row==2 && l==3 ? 3 : 0); } }
    const uint32_t exponent=100+values()%28; u.fog[0]=exponent<<11|(values()&2047); u.fog[2]=values()%4; u.fog[1]=uint32_t(std::ldexp(16777216.0*(1.0+real(.01f,.5f)),-int(u.fog[2]))); u.fog[3]=uint32_t(ortho)<<20|2u<<21; return s;
}
}
