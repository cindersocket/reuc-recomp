#pragma once
#include "tev_cg.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <random>
// GX's rules for one pixel in whole numbers, as in renderer/shaders/tev.slang and smoke.slang (no indirect texturing).
namespace tev_check {
using Pixel=std::array<float,4>;
struct Inputs { std::array<std::array<Pixel,8>,8> texel; std::array<Pixel,2> color; std::array<Pixel,4> registers,konst; float fog_depth=0,fog_offset=0; std::array<float,3> fog_color{}; };
inline int byte(float v) { return int(std::floor(v*255.f+.5f))&255; }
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
inline std::optional<Pixel> evaluate(const uc::TevCgKey& key,const Inputs& in,int color_step=0,int alpha_step=0) {
    auto r=in.registers; Pixel result{}; const auto& m=key.material;
    for(uint32_t i=0;i<m.stages;++i) {
        const auto& s=m.stage[i]; Pixel tex{1,1,1,1},ras{}; if(s.order&64) tex=in.texel[s.order&7][s.order>>3&7]; const uint32_t channel=s.order>>7&7; if(channel<2) ras=in.color[channel];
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
    constexpr uint32_t curves[]={2,4,5,6,7}; if(pick(2)) k.fog=curves[pick(5)]<<21;
    return k;
}
struct Judged { bool judged=false; int difference=0; };
// Compares a pixel (nothing: dropped) with the exact one. A program in floats does not round after each stage, so it may be one step beside the exact value there and
// take the other side of a compare, the alpha test or a wrap. Not judged: a pixel whose exact result changes a lot when all stages are off by one step.
// `inputs`: the interpolated colors are only known to one step (console).
inline Judged judge(const uc::TevCgKey& key,const Inputs& in,const std::optional<Pixel>& got,bool inputs=false) {
    const auto exact=evaluate(key,in); int spread=0;
    for(int color=-1;color<=1;++color) for(int alpha=-1;alpha<=1;++alpha) for(int input=inputs ? -1 : 0;input<=(inputs ? 1 : 0);++input) {
        auto other=in; if(input) for(auto& c:other.color) for(auto& v:c) v=std::clamp(v+input/255.f,0.f,1.f);
        const auto b=evaluate(key,other,color,alpha); if(b.has_value()!=exact.has_value()) return {}; if(b) for(int l=0;l<4;++l) spread=std::max(spread,std::abs(byte((*b)[l])-byte((*exact)[l])));
    }
    if(spread>24) return {};
    if(got.has_value()!=exact.has_value()) return {true,255};
    if(!got) return {true,0};
    int d=0; for(int l=0;l<4;++l) d=std::max(d,std::abs(byte(std::clamp((*got)[l],0.f,1.f))-byte((*exact)[l]))); return {true,std::max(0,d-spread)};
}
}
