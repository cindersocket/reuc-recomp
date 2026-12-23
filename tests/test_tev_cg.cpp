// The Vita's generated fragment programs (renderer/tev_cg.h) against GX's whole-number rules (tools/tev_check/reference.h): random materials, random inputs.
#include "../tools/tev_check/reference.h"
#include <cstdio>
typedef float float2 __attribute__((ext_vector_type(2)));
typedef float float3 __attribute__((ext_vector_type(3)));
typedef float float4 __attribute__((ext_vector_type(4)));
typedef int int3 __attribute__((ext_vector_type(3)));
namespace {
struct sampler2D { const tev_check::Inputs* in; uint32_t map; };
struct Block { float4 v[64]; } b_own,b_rows,b_normals,b_colors,b_coords,b_registers,b_few;   // the uniform buffers, laid out as tev_cg.h says
float2 v_fog; float4 v_color0,v_color1,*reg=b_registers.v,*reg_low=reg+4,*konst=reg+8; bool dropped;
sampler2D map0,map1,map2,map3,map4,map5,map6,map7;
float4 make4(float v) { return {v,v,v,v}; } float4 make4(float3 v,float a) { return {v.x,v.y,v.z,a}; }
float4 pixel(const tev_check::Pixel& p) { return {p[0],p[1],p[2],p[3]}; }
float3 make3(float v) { return {v,v,v}; } float3 make3(float a,float b,float c) { return {a,b,c}; } float3 make3(int3 v) { return {v.x ? 1.f : 0.f,v.y ? 1.f : 0.f,v.z ? 1.f : 0.f}; }
float4 tex2D(sampler2D s,float2 uv) { return pixel(s.in->moving ? tev_check::wave(s.map,uv.x,uv.y,s.in->size[s.map]) : s.in->texel[s.map][size_t(uv.x)]); }
float2 abs(float2 v) { return {std::abs(v.x),std::abs(v.y)}; } float4 *map_size=b_few.v+2,*ind_matrix=b_few.v+10,*ind_scale=b_few.v+16;
float saturate(float v) { return std::clamp(v,0.f,1.f); } float clamp(float v,float a,float b) { return std::clamp(v,a,b); }
template<class F> float3 each(float3 v,F f) { return {f(v.x),f(v.y),f(v.z)}; }
float3 saturate(float3 v) { return each(v,[](float x) { return saturate(x); }); } float3 clamp(float3 v,float a,float b) { return each(v,[=](float x) { return std::clamp(x,a,b); }); }
float floor(float v) { return std::floor(v); } float3 floor(float3 v) { return each(v,[](float x) { return std::floor(x); }); }
float fmod(float v,float m) { return std::fmod(v,m); } float3 fmod(float3 v,float m) { return each(v,[=](float x) { return std::fmod(x,m); }); }
float exp2(float v) { return std::exp2(v); } float dot(float3 a,float3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
float lerp(float a,float b,float t) { return a+(b-a)*t; } float3 lerp(float3 a,float3 b,float3 t) { return a+(b-a)*t; } float3 lerp(float3 a,float3 b,float t) { return a+(b-a)*t; }
float2 make2(float a,float b) { return {a,b}; } float4 make4(float a,float b,float c,float d) { return {a,b,c,d}; } float4 make4(float2 v,float b,float c) { return {v.x,v.y,b,c}; }
float dot(float2 a,float2 b) { return a.x*b.x+a.y*b.y; } float dot(float4 a,float4 b) { return a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w; } float sqrt(float v) { return std::sqrt(v); } float3 normalize(float3 v) { return v/std::sqrt(dot(v,v)); }
float max(float a,float b) { return std::max(a,b); } float4 saturate(float4 v) { return {saturate(v.x),saturate(v.y),saturate(v.z),saturate(v.w)}; }
float3 a_position,a_normal; float2 a_uv0,a_uv1,a_uv2,a_uv3,a_uv4,a_uv5,a_uv6,a_uv7; float4 a_color0,a_color1; float a_row;
float4 v_position,*projection=b_own.v,*position_rows=b_rows.v,*normal_rows=b_normals.v,*material=b_colors.v,*ambient=material+2,*light_color=material+4,*light_cosine=material+12,*light_distance=material+20,*light_position=material+28,*light_direction=material+36,*texture_rows=b_coords.v,*post_rows=texture_rows+24;
struct Coordinate { float3 v; bool three; Coordinate& operator=(float3 a) { v=a; three=true; return *this; } Coordinate& operator=(float2 a) { v={a.x,a.y,1}; three=false; return *this; } };   // the vertex program writes two or three lanes
namespace pixels { float2 v_uv0,v_uv1,v_uv2,v_uv3,v_uv4,v_uv5,v_uv6,v_uv7; }
namespace vertex { Coordinate v_uv0,v_uv1,v_uv2,v_uv3,v_uv4,v_uv5,v_uv6,v_uv7; }
#define discard return (dropped=true,float4{})
using Program=float4(*)();
#include "tev_cg_programs.inc"
template<class A> void rows(float4* to,const A& from,float scale=1) { for(size_t i=0;i<std::size(from);++i) to[i]=float4{from[i][0],from[i][1],from[i][2],from[i][3]}*scale; }
int vertices() {
    std::mt19937 shape(5),values(6),inputs(8); const auto real=[&](float a,float b) { return a+(b-a)*float(inputs()%100001)/100000.f; }; long wrong=0,all=0; double worst[4]{};   // position, color, coordinate, fog
    for(size_t i=0;i<std::size(vertex_programs);++i) {
        const auto s=tev_check::random_setup(shape,values); uc::TevCg f; f.coords=shape()&255; f.color0=shape()%8; f.color1=shape()%2; f.fog=shape()%2; const auto key=uc::vertex_cg_key(s.uniforms,f,i%2,true); const auto cg=uc::vertex_cg(key); const auto& u=s.uniforms;
        rows(projection,s.projection); rows(material,u.materials); rows(ambient,u.ambient); rows(texture_rows,u.tex_rows); rows(post_rows,u.post_rows); const auto fr=uc::fog_rows(u,s.projection); for(int k=0;k<2;++k) b_own.v[4+k].xy=float2{fr[k][0],fr[k][1]};
        for(int l=0;l<8;++l) { const auto& g=u.lights[l]; const auto v=[](const std::array<float,4>& a) { return float4{a[0],a[1],a[2],a[3]}; }; light_color[l]=v(g.color)/255.f; light_cosine[l]=v(g.cosine); light_distance[l]=v(g.distance); light_position[l]=v(g.position); light_direction[l]=v(g.direction); }
        const uint32_t current=inputs()%10*3;
        for(int n=0;n<200;++n) {
            tev_check::VertexInputs in; for(auto& v:in.position) v=real(-10,10); for(auto& v:in.normal) v=real(-1,1); for(auto& t:in.uv) for(auto& v:t) v=real(-4,4); for(auto& c:in.color) for(auto& v:c) v=float(inputs()%256)/255.f; in.row=i%2 ? inputs()%10*3 : current;
            for(int k=0;k<(i%2 ? 64 : 3);++k) position_rows[k]=pixel(s.positions[(i%2 ? 0 : current)+k]); for(int k=0;k<(i%2 ? 32 : 3);++k) normal_rows[k]=pixel(s.normals[(i%2 ? 0 : current)+k]);
            a_position={in.position[0],in.position[1],in.position[2]}; a_normal={in.normal[0],in.normal[1],in.normal[2]}; a_color0=pixel(in.color[0]); a_color1=pixel(in.color[1]); a_row=float(in.row); float2* uvs[]={&a_uv0,&a_uv1,&a_uv2,&a_uv3,&a_uv4,&a_uv5,&a_uv6,&a_uv7}; for(int k=0;k<8;++k) *uvs[k]=float2{in.uv[k][0],in.uv[k][1]};
            vertex_programs[i](); const auto r=tev_check::transform(s,in); double e[4]{}; const auto apart=[](double a,double b,double unit) { return std::abs(a-b)/std::max(unit,std::abs(b)); };
            for(int l=0;l<4;++l) e[0]=std::max(e[0],apart(v_position[l],r.position[l],1)); const float4 colors[]={v_color0,v_color1}; for(int c=0;c<2;++c) if(c ? f.color1 : f.color0) for(int l=0;l<4;++l) e[1]=std::max(e[1],std::abs(double(colors[c][l])-r.color[c][l])*255);
            const Coordinate* out[]={&vertex::v_uv0,&vertex::v_uv1,&vertex::v_uv2,&vertex::v_uv3,&vertex::v_uv4,&vertex::v_uv5,&vertex::v_uv6,&vertex::v_uv7};
            for(int k=0;k<8;++k) if(f.coords>>k&1) { if(out[k]->three!=bool(cg.projected>>k&1)) e[2]=1; for(int l=0;l<3;++l) e[2]=std::max(e[2],apart(out[k]->v[l],r.uv[k][l],1)); }
            if(f.fog) e[3]=apart(v_fog.x/v_fog.y,r.fog,1); ++all; for(int k=0;k<4;++k) worst[k]=std::max(worst[k],e[k]);
            if((e[0]>1e-4 || e[1]>7 || e[2]>1e-3 || e[3]>1e-3) && ++wrong<=5) std::fprintf(stderr,"vertex program %zu, vertex %d: position %g, color %g, coordinate %g, fog %g\n%s\n",i,n,e[0],e[1],e[2],e[3],cg.source.c_str());
        }
    }
    std::printf("%zu vertex programs, %ld vertices, %ld wrong. Largest difference: position %.1e, color %.1f of 255, coordinates %.1e, fog %.1e\n",std::size(vertex_programs),all,wrong,worst[0],worst[1],worst[2],worst[3]); return wrong!=0;
}
}
int main() {
    std::mt19937 rng(20261223),values(7); const auto pick=[&](uint32_t n) { return uint32_t(values()%n); }; const auto unit=[&] { return (pick(8) ? pick(256) : pick(2)*255)/255.f; };
    int wrong=0,failed=0; long judged=0,open=0; std::array<long,5> steps{};
    using namespace pixels;
    float2* uvs[]={&v_uv0,&v_uv1,&v_uv2,&v_uv3,&v_uv4,&v_uv5,&v_uv6,&v_uv7}; for(int k=0;k<8;++k) *uvs[k]=float2{float(k),0};
    const auto report=[&](const char* what,size_t n) { std::printf("%zu %s, %ld pixels judged (%ld not): off by 0-1 step %ld, 2 %ld, 3-4 %ld, 5-8 %ld, more %ld\n",n,what,judged,open,steps[0],steps[1],steps[2],steps[3],steps[4]); };
    for(size_t i=0;i<std::size(programs);++i) {
        if(i==kMoving) { report("materials",i); failed|=wrong*10000L>judged || judged<open*20; wrong=0; judged=open=0; steps={}; }
        const auto key=i<kMoving ? tev_check::random_material(rng) : tev_check::random_moving(rng); b_few.v[0].xy=float2{float(key.alpha&255),float(key.alpha>>8&255)};
        for(int n=0;n<200;++n) {
            tev_check::Inputs in; for(auto& m:in.texel) for(auto& t:m) for(auto& v:t) v=unit(); for(auto& c:in.color) for(auto& v:c) v=unit(); for(auto& k:in.konst) for(auto& v:k) v=unit();
            for(auto& r:in.registers) for(auto& v:r) v=n%2 ? (int(pick(2048))-1024)/255.f : unit();   // the registers are 11 bits wide
            in.fog_depth=unit()*1.5f; in.fog_offset=pick(2)*.1f; b_few.v[0].w=in.fixed_alpha=unit(); for(auto& v:in.fog_color) v=unit();
            sampler2D* maps[]={&map0,&map1,&map2,&map3,&map4,&map5,&map6,&map7}; for(int m=0;m<8;++m) *maps[m]={&in,uint32_t(m)};
            if(i>=kMoving) { tev_check::random_movement(values,in); gx::DrawUniform u; u.indirect=in.indirect; const auto r=uc::indirect_rows(u); rows(ind_matrix,r.matrix); rows(ind_scale,r.scale); for(int k=0;k<8;++k) { *uvs[k]=float2{in.uv[k][0],in.uv[k][1]}; map_size[k].xy=float2{in.size[k][0],in.size[k][1]}; } }
            v_color0=pixel(in.color[0]); v_color1=pixel(in.color[1]); for(int r=0;r<4;++r) { auto low=in.registers[r]; for(auto& v:low) v=tev_check::byte(v)/255.f; reg[r]=pixel(in.registers[r]); reg_low[r]=pixel(low); konst[r]=pixel(in.konst[r]); }
            v_fog=float2{in.fog_depth*3,3}; b_few.v[0].z=in.fog_offset; b_few.v[1].xyz=float3{in.fog_color[0],in.fog_color[1],in.fog_color[2]}; dropped=false;
            const float4 p=programs[i](); const auto got=dropped ? std::nullopt : std::optional(tev_check::Pixel{p.x,p.y,p.z,p.w}); const auto j=tev_check::judge(key,in,got);
            if(!j.judged) { ++open; continue; } ++judged; ++steps[j.difference<=1 ? 0 : j.difference<=2 ? 1 : j.difference<=4 ? 2 : j.difference<=8 ? 3 : 4];
            if(j.difference>4 && ++wrong<=5) std::fprintf(stderr,"material %zu, inputs %d: off by %d\n%s\n",i,n,j.difference,uc::tev_cg(key).source.c_str());
        }
    }
    report("materials with indirect stages",std::size(programs)-kMoving);
    // A few pixels are on the edge of a compare with stages that round in opposite directions; an error in the generator moves thousands.
    if(vertices()) return 1;
    return failed || wrong*1000L>judged || judged<open*2;
}
