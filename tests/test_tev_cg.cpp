// The Vita's generated fragment programs (renderer/tev_cg.h) against GX's whole-number rules (tools/tev_check/reference.h): random materials, random inputs.
#include "../tools/tev_check/reference.h"
#include <cstdio>
typedef float float2 __attribute__((ext_vector_type(2)));
typedef float float3 __attribute__((ext_vector_type(3)));
typedef float float4 __attribute__((ext_vector_type(4)));
typedef int int3 __attribute__((ext_vector_type(3)));
namespace {
struct sampler2D { const std::array<tev_check::Pixel,8>* texel; };
float2 v_uv0,v_uv1,v_uv2,v_uv3,v_uv4,v_uv5,v_uv6,v_uv7,v_fog,alpha_reference;
float4 v_color0,v_color1,reg[4],reg_low[4],konst[4]; float3 fog_color; float fog_offset; bool dropped;
sampler2D map0,map1,map2,map3,map4,map5,map6,map7;
float4 make4(float v) { return {v,v,v,v}; } float4 make4(float3 v,float a) { return {v.x,v.y,v.z,a}; }
float4 pixel(const tev_check::Pixel& p) { return {p[0],p[1],p[2],p[3]}; }
float3 make3(float v) { return {v,v,v}; } float3 make3(float a,float b,float c) { return {a,b,c}; } float3 make3(int3 v) { return {v.x ? 1.f : 0.f,v.y ? 1.f : 0.f,v.z ? 1.f : 0.f}; }
float4 tex2D(sampler2D s,float2 uv) { return pixel((*s.texel)[size_t(uv.x)]); }
float saturate(float v) { return std::clamp(v,0.f,1.f); } float clamp(float v,float a,float b) { return std::clamp(v,a,b); }
template<class F> float3 each(float3 v,F f) { return {f(v.x),f(v.y),f(v.z)}; }
float3 saturate(float3 v) { return each(v,[](float x) { return saturate(x); }); } float3 clamp(float3 v,float a,float b) { return each(v,[=](float x) { return std::clamp(x,a,b); }); }
float floor(float v) { return std::floor(v); } float3 floor(float3 v) { return each(v,[](float x) { return std::floor(x); }); }
float fmod(float v,float m) { return std::fmod(v,m); } float3 fmod(float3 v,float m) { return each(v,[=](float x) { return std::fmod(x,m); }); }
float exp2(float v) { return std::exp2(v); } float dot(float3 a,float3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
float lerp(float a,float b,float t) { return a+(b-a)*t; } float3 lerp(float3 a,float3 b,float3 t) { return a+(b-a)*t; } float3 lerp(float3 a,float3 b,float t) { return a+(b-a)*t; }
#define discard return (dropped=true,float4{})
using Program=float4(*)();
#include "tev_cg_programs.inc"
}
int main() {
    std::mt19937 rng(20261223),values(7); const auto pick=[&](uint32_t n) { return uint32_t(values()%n); }; const auto unit=[&] { return (pick(8) ? pick(256) : pick(2)*255)/255.f; };
    int wrong=0; long judged=0,open=0; std::array<long,5> steps{};
    v_uv0=float2{0,0}; v_uv1=float2{1,0}; v_uv2=float2{2,0}; v_uv3=float2{3,0}; v_uv4=float2{4,0}; v_uv5=float2{5,0}; v_uv6=float2{6,0}; v_uv7=float2{7,0};
    for(size_t i=0;i<std::size(programs);++i) {
        const auto key=tev_check::random_material(rng); alpha_reference=float2{float(key.alpha&255),float(key.alpha>>8&255)};
        for(int n=0;n<200;++n) {
            tev_check::Inputs in; for(auto& m:in.texel) for(auto& t:m) for(auto& v:t) v=unit(); for(auto& c:in.color) for(auto& v:c) v=unit(); for(auto& k:in.konst) for(auto& v:k) v=unit();
            for(auto& r:in.registers) for(auto& v:r) v=n%2 ? (int(pick(2048))-1024)/255.f : unit();   // the registers are 11 bits wide
            in.fog_depth=unit()*1.5f; in.fog_offset=pick(2)*.1f; for(auto& v:in.fog_color) v=unit();
            sampler2D* maps[]={&map0,&map1,&map2,&map3,&map4,&map5,&map6,&map7}; for(int m=0;m<8;++m) maps[m]->texel=&in.texel[m];
            v_color0=pixel(in.color[0]); v_color1=pixel(in.color[1]); for(int r=0;r<4;++r) { auto low=in.registers[r]; for(auto& v:low) v=tev_check::byte(v)/255.f; reg[r]=pixel(in.registers[r]); reg_low[r]=pixel(low); konst[r]=pixel(in.konst[r]); }
            v_fog=float2{in.fog_depth*3,3}; fog_offset=in.fog_offset; fog_color=float3{in.fog_color[0],in.fog_color[1],in.fog_color[2]}; dropped=false;
            const float4 p=programs[i](); const auto got=dropped ? std::nullopt : std::optional(tev_check::Pixel{p.x,p.y,p.z,p.w}); const auto j=tev_check::judge(key,in,got);
            if(!j.judged) { ++open; continue; } ++judged; ++steps[j.difference<=1 ? 0 : j.difference<=2 ? 1 : j.difference<=4 ? 2 : j.difference<=8 ? 3 : 4];
            if(j.difference>4 && ++wrong<=5) std::fprintf(stderr,"material %zu, inputs %d: off by %d\n%s\n",i,n,j.difference,uc::tev_cg(key).source.c_str());
        }
    }
    std::printf("%zu materials, %ld pixels judged (%ld not): off by 0-1 step %ld, 2 %ld, 3-4 %ld, 5-8 %ld, more %ld\n",std::size(programs),judged,open,steps[0],steps[1],steps[2],steps[3],steps[4]);
    // A few pixels are on the edge of a compare with stages that round in opposite directions; an error in the generator moves thousands.
    return wrong*10000L>judged || judged<open*20;
}
