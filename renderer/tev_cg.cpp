#include "tev_cg.h"
#include <algorithm>
#include <cctype>
#include <span>
#include <algorithm>
#include <bit>
#include <cmath>

namespace uc {
namespace {
std::string number(uint32_t v) { return std::to_string(v); }
constexpr char kLanes[]="rgba";
// A value and whether it can leave 0..1; then A, B and C, which are eight bits wide in the hardware, have to wrap it.
struct Value { std::string text; bool wide=false; std::string low={}; };   // low: a ready text of the wrapped value
struct Registers { std::array<bool,4> color,alpha; std::array<bool,4> color_start,alpha_start; };
std::string swizzle(uint32_t table) { std::string s="."; for(int i=0;i<4;++i) s+=kLanes[(table>>(i*2))&3]; return s==".rgba" ? "" : s; }

class Writer {
public:
    explicit Writer(const TevCgKey& key) : key_(key),m_(key.material) {}
    TevCg run() {
        TevCg result;
        if(!m_.stages || m_.stages>16) return result;
        registers_.color.fill(true); registers_.alpha.fill(true); registers_.color_start.fill(true); registers_.alpha_start.fill(true);
        for(uint32_t i=0;i<m_.stages;++i) stage(i);
        const auto& last=m_.stage[m_.stages-1];
        body_+="    float4 result=float4(r"+number((last.color>>22)&3)+".rgb,r"+number((last.alpha>>22)&3)+".a);\n";
        alpha_test(); fog();
        body_+=key_.fixed_alpha ? "    return float4(result.rgb,fixed_alpha);\n}\n" : "    return result;\n}\n";
        result.maps=maps_; result.coords=coords_; result.color0=color_[0]; result.color1=color_[1]; result.fog=fog_; result.indirect=indirect_;
        std::string head;
        if(compare_) head+="float3 q3(float3 v) { return fmod(floor(v*255.0+0.5)+1024.0,256.0); }\nfloat q1(float v) { return fmod(floor(v*255.0+0.5)+1024.0,256.0); }\n";
        head+="float4 main(";
        uint32_t free=0;
        for(uint32_t i=0;i<8;++i) if(coords_>>i&1) { head+=(key_.projected>>i&1 ? "float3 v_uv" : "float2 v_uv")+number(i)+" : TEXCOORD"+number(i)+", "; free=i+1; }
        for(uint32_t i=0;i<2;++i) if(color_[i]) head+="float4 v_color"+number(i)+" : COLOR"+number(i)+", ";
        if(fog_) head+="float2 v_fog : TEXCOORD"+number(free)+", ";
        for(uint32_t i=0;i<8;++i) if(maps_>>i&1) head+="uniform sampler2D map"+number(i)+", ";
        head+="uniform float4 reg[4], uniform float4 reg_low[4], uniform float4 konst[4], uniform float2 alpha_reference, uniform float fog_offset, uniform float3 fog_color"; head+=key_.fixed_alpha ? ", uniform float fixed_alpha" : ""; head+=indirect_ ? ", uniform float2 map_size[8], uniform float4 ind_matrix[6], uniform float4 ind_scale[4]) : COLOR {\n" : ") : COLOR {\n";
        head+="    float4 r0=reg[0], r1=reg[1], r2=reg[2], r3=reg[3];\n";
        result.source=head+body_; return result;
    }
private:
    // K of a stage: rgb as three lanes, alpha as one
    static std::string konst_color(uint32_t s) {
        if(s<8) return "float3("+eighths(s)+")";
        if(s>=12 && s<16) return "konst["+number(s-12)+"].rgb";
        if(s>=16) return std::string("konst[")+number((s-16)&3)+"]."+std::string(3,kLanes[(s-16)>>2]);
        return "float3(0.0)";
    }
    static std::string konst_alpha(uint32_t s) { return s<8 ? eighths(s) : s>=16 ? std::string("konst[")+number((s-16)&3)+"]."+kLanes[(s-16)>>2] : "0.0"; }
    static std::string eighths(uint32_t s) { return number((8-s)*125/1000)+"."+std::string(3-number((8-s)*125%1000).size(),'0')+number((8-s)*125%1000); }
    Value color(uint32_t s,const std::string& tex,const std::string& ras,uint32_t konst) const {
        if(s<8) {
            const uint32_t r=s/2; const bool alpha=s&1; const std::string lanes=alpha ? ".aaa" : ".rgb";
            const bool wide=alpha ? registers_.alpha[r] : registers_.color[r],start=alpha ? registers_.alpha_start[r] : registers_.color_start[r];
            return {"r"+number(r)+lanes,wide,start ? "reg_low["+number(r)+"]"+lanes : ""};
        }
        switch(s) {
        case 8: return {tex+".rgb"}; case 9: return {tex+".aaa"}; case 10: return {ras+".rgb"}; case 11: return {ras+".aaa"};
        case 12: return {"float3(1.0)"}; case 13: return {"float3(0.501961)"}; case 14: return {konst_color(konst&31)}; default: return {"float3(0.0)"};
        }
    }
    Value alpha(uint32_t s,const std::string& tex,const std::string& ras,uint32_t konst) const {
        if(s<4) return {"r"+number(s)+".a",registers_.alpha[s],registers_.alpha_start[s] ? "reg_low["+number(s)+"].a" : ""};
        switch(s) { case 4: return {tex+".a"}; case 5: return {ras+".a"}; case 6: return {konst_alpha(konst>>5&31)}; default: return {"0.0"}; }
    }
    std::string low(const Value& v,int lanes) {
        if(!v.wide) return v.text;
        if(!v.low.empty()) return v.low;
        compare_=true; return std::string(lanes==3 ? "q3(" : "q1(")+v.text+")/255.0";
    }
    std::string quantized(const Value& v,int lanes) { compare_=true; return (lanes==3 ? "q3(" : "q1(")+v.text+")"; }
    // (A,B) of a compare on 1, 2 or 3 bytes as whole numbers
    std::string packed(const Value& v,uint32_t mode) {
        const std::string q=quantized(v,3);
        return mode==0 ? q+".r" : mode==1 ? "dot("+q+",float3(1.0,256.0,0.0))" : "dot("+q+",float3(1.0,256.0,65536.0))";
    }
    static bool zero(const std::string& s) { return s=="0.0" || s=="float3(0.0)"; }
    static bool one(const std::string& s) { return s=="1.0" || s=="1.000" || s=="float3(1.0)" || s=="float3(1.000)"; }
    // D +- (A*(1-C)+B*C), bias, scale; `wide` tells whether the result can leave 0..1 before the clamp
    static std::string blend(const std::string& a,const std::string& b,const std::string& c,const std::string& d,uint32_t env,bool d_wide,bool& wide) {
        std::string mix;
        if(zero(c) || a==b) mix=a; else if(one(c)) mix=b;
        else if(zero(a)) mix=zero(b) ? b : one(b) ? c : b+"*"+c;
        else if(zero(b)) mix=a+"*(1.0-"+c+")";
        else mix="lerp("+a+","+b+","+c+")";
        const bool subtract=env>>18&1; const uint32_t bias=env>>16&3,scale=env>>20&3;
        std::string sum=zero(mix) ? d : zero(d) ? (subtract ? "-("+mix+")" : mix) : d+(subtract ? "-" : "+")+mix;
        wide=d_wide || (!zero(mix) && (subtract || !zero(d))) || bias || scale==1 || scale==2;
        if(bias) sum+=bias==1 ? "+0.501961" : "-0.501961";
        if(scale) sum="("+sum+")*"+(scale==1 ? "2.0" : scale==2 ? "4.0" : "0.5");
        return sum;
    }
    std::string coordinate(uint32_t i) { coords_|=1u<<i; const std::string uv="v_uv"+number(i); return key_.projected>>i&1 ? uv+".xy/("+uv+".z!=0.0 ? "+uv+".z : 1.0)" : uv; }
    // The coordinate of a stage whose texture is moved by another one. The hardware counts in 1/128 texel; here the moving texture's value and its shift are whole, the rest is not.
    std::string moved(uint32_t index) {
        const auto& s=m_.stage[index]; const uint32_t command=s.indirect,map=s.order&7,which=command&3,format=command>>2&3,bias=command>>4&7,matrix=command>>9&15; const std::string n=number(index);
        const uint32_t from=m_.indirect_order>>(which*6)&7,from_coord=m_.indirect_order>>(which*6+3)&7; indirect_=true;
        std::string at="map_size["+number(map)+"]"; body_+="    float2 u"+n+"=("+coordinate(s.order>>3&7)+")*"+at+";\n";
        const auto wrapped=[&](const char* lane,uint32_t mode) { const std::string v="u"+n+lane,size=number(512>>mode)+".0"; return mode==0 ? v : mode<6 ? v+"-"+size+"*floor("+v+"/"+size+")" : std::string("0.0"); };
        const uint32_t x=command>>13&7,y=command>>16&7; std::string sum=x||y ? "float2("+wrapped(".x",x)+","+wrapped(".y",y)+")" : "u"+n;
        if(matrix&3) {
            maps_|=1u<<from; const std::string row=number(((matrix&3)-1)*2),second=number(((matrix&3)-1)*2+1),o="o"+n;
            std::string value="floor(tex2D(map"+number(from)+",("+coordinate(from_coord)+")*ind_scale["+number(which)+"].xy).abg*255.0+0.5)"; if(format) value="floor("+value+"/"+number(4u<<format)+".0)";
            const char* step=format ? "1.0" : "-128.0"; if(bias) value+="+float3("+std::string(bias&1 ? step : "0.0")+","+(bias&2 ? step : "0.0")+","+(bias&4 ? step : "0.0")+")";
            body_+="    float3 "+o+"="+value+";\n";
            sum+=matrix<4 ? "+float2(dot(ind_matrix["+row+"].xyz,"+o+"),dot(ind_matrix["+second+"].xyz,"+o+"))" : "+u"+n+"*("+o+(matrix<8 ? ".x" : ".y")+"*ind_matrix["+row+"].w)";
        }
        if((command>>20&1) && !previous_.empty()) sum+="+"+previous_;
        previous_="w"+n; body_+="    float2 w"+n+"="+sum+";\n"; at="w"+n+"/"+at;
        return key_.copies>>map&1 ? "1.0-abs(1.0-abs("+at+"))" : at;
    }
    void stage(uint32_t index) {
        const auto& s=m_.stage[index]; const std::string n=number(index),tex="t"+n;
        const uint32_t ce=s.color,ae=s.alpha;
        const auto reads=[&](uint32_t color_first,uint32_t alpha_source) {
            for(int i=0;i<4;++i) { const uint32_t c=ce>>(i*4)&15; if(c==color_first || c==color_first+1) return true; if((ae>>(4+i*3)&7)==alpha_source) return true; } return false;
        };
        const bool textured=s.order&64; const std::string at=textured && s.indirect ? moved(index) : "";   // also when nothing reads the texture: a later stage may add this shift
        if(reads(8,4)) {
            std::string value="float4(1.0)";
            if(textured) { const uint32_t map=s.order&7; maps_|=1u<<map; value="tex2D(map"+number(map)+","+(s.indirect ? at : coordinate(s.order>>3&7))+")"+swizzle(m_.swaps[ae>>2&3]); }
            body_+="    float4 "+tex+"="+value+";\n";
        }
        std::string ras="float4(0.0)";
        if(reads(10,5)) {
            const uint32_t channel=s.order>>7&7; std::string value="float4(0.0)";
            if(channel<2) { color_[channel]=true; value="v_color"+number(channel)+swizzle(m_.swaps[ae&3]); }
            ras="c"+n; body_+="    float4 "+ras+"="+value+";\n";
        }
        const Value a=color(ce>>12&15,tex,ras,s.konst),b=color(ce>>8&15,tex,ras,s.konst),c=color(ce>>4&15,tex,ras,s.konst),d=color(ce&15,tex,ras,s.konst);
        const Value aa=alpha(ae>>13&7,tex,ras,s.konst),ab=alpha(ae>>10&7,tex,ras,s.konst),ac=alpha(ae>>7&7,tex,ras,s.konst),ad=alpha(ae>>4&7,tex,ras,s.konst);
        bool color_wide=true,alpha_wide=true; std::string rgb,al;
        const auto relation=[](uint32_t env) { return std::string(env>>18&1 ? "==" : ">"); };
        // In a compare C is added as it is, not wrapped
        if((ce>>16&3)==3) {
            const uint32_t mode=ce>>20&3;
            rgb=d.text+"+"+(mode==3 ? "float3("+quantized(a,3)+relation(ce)+quantized(b,3)+")*"+c.text : "(("+packed(a,mode)+relation(ce)+packed(b,mode)+") ? "+c.text+" : float3(0.0))");
        } else rgb=blend(low(a,3),low(b,3),low(c,3),d.text,ce,d.wide,color_wide);
        if((ae>>16&3)==3) {
            const uint32_t mode=ae>>20&3;
            al=ad.text+"+(("+(mode==3 ? quantized(aa,1)+relation(ae)+quantized(ab,1) : packed(a,mode)+relation(ae)+packed(b,mode))+") ? "+ac.text+" : 0.0)";
        } else al=blend(low(aa,1),low(ab,1),low(ac,1),ad.text,ae,ad.wide,alpha_wide);
        const uint32_t to=ce>>22&3,alpha_to=ae>>22&3;
        const auto limited=[](const std::string& v,bool clamp,bool wide) { return !wide ? v : clamp ? "saturate("+v+")" : "clamp("+v+",-4.0,4.0)"; };
        // both halves read the registers as they were before the stage
        body_+="    float3 n"+n+"="+limited(rgb,ce>>19&1,color_wide)+"; r"+number(alpha_to)+".a="+limited(al,ae>>19&1,alpha_wide)+"; r"+number(to)+".rgb=n"+n+";\n";
        registers_.color[to]=color_wide && !(ce>>19&1); registers_.alpha[alpha_to]=alpha_wide && !(ae>>19&1); registers_.color_start[to]=false; registers_.alpha_start[alpha_to]=false;
    }
    void alpha_test() {
        const uint32_t first=key_.alpha>>16&7,second=key_.alpha>>19&7,logic=key_.alpha>>22&3;
        const auto test=[](uint32_t op,const char* lane) -> std::string { constexpr const char* ops[]={"","<","==","<=",">","!=",">=",""}; return op==0 ? "false" : op==7 ? "true" : std::string("alpha")+ops[op]+"alpha_reference."+lane; };
        std::string a=test(first,"x"),b=test(second,"y"),pass;
        const auto negate=[](const std::string& v) -> std::string { return v=="true" ? "false" : v=="false" ? "true" : "!("+v+")"; };
        if(logic==0) pass=a=="false"||b=="false" ? "false" : a=="true" ? b : b=="true" ? a : "("+a+") && ("+b+")";
        else if(logic==1) pass=a=="true"||b=="true" ? "true" : a=="false" ? b : b=="false" ? a : "("+a+") || ("+b+")";
        else { if(logic==3) b=negate(b); pass=b=="false" ? a : b=="true" ? negate(a) : a=="false" ? b : a=="true" ? negate(b) : "("+a+") != ("+b+")"; }
        if(pass=="true") return;
        if(pass=="false") { body_+="    discard;\n"; return; }
        body_+="    float alpha=floor(saturate(result.a)*255.0+0.5);\n    if(!("+pass+")) discard;\n";
    }
    void fog() {
        const uint32_t curve=key_.fog>>21&7; if(!curve) return;
        fog_=true; body_+="    float f=saturate(v_fog.x/v_fog.y-fog_offset);\n";
        if(curve==4) body_+="    f=1.0-exp2(-8.0*f);\n"; else if(curve==5) body_+="    f=1.0-exp2(-8.0*f*f);\n";
        else if(curve==6) body_+="    f=exp2(-8.0*(1.0-f));\n"; else if(curve==7) body_+="    f=exp2(-8.0*(1.0-f)*(1.0-f));\n";
        body_+="    result.rgb=lerp(saturate(result.rgb),fog_color,f);\n";
    }
    const TevCgKey& key_; const gx::TevMaterial& m_;
    Registers registers_{}; std::string body_; uint32_t maps_=0,coords_=0; std::array<bool,2> color_{}; bool fog_=false,compare_=false,indirect_=false; std::string previous_;
};
}
TevCg tev_cg(const TevCgKey& key) { return Writer(key).run(); }
IndirectRows indirect_rows(const gx::DrawUniform& u) {
    IndirectRows r; const auto lane=[](uint32_t v) { return float(int32_t(v<<21)>>21); };   // 11 bits with a sign
    for(int m=0;m<3;++m) {
        const uint32_t* w=&u.indirect[m*3]; const int exponent=int((w[0]>>22&3)|(w[1]>>22&3)<<2|(w[2]>>22&3)<<4); const float step=std::ldexp(1.f,exponent-17);
        for(int l=0;l<3;++l) { r.matrix[m*2][l]=lane(w[l])*step/1024; r.matrix[m*2+1][l]=lane(w[l]>>11)*step/1024; } r.matrix[m*2][3]=step/256;
    }
    for(int i=0;i<4;++i) { const uint32_t s=u.indirect[10+i/2]>>(i%2*8); r.scale[i]={std::ldexp(1.f,-int(s&15)),std::ldexp(1.f,-int(s>>4&15)),0,0}; }
    return r;
}

VertexCgKey vertex_cg_key(const gx::DrawUniform& u,const TevCg& fragment,bool indexed,bool normals) {
    VertexCgKey k; k.coords=fragment.coords; k.color0=fragment.color0; k.color1=fragment.color1; k.fog=fragment.fog; k.indexed=indexed; k.normals=normals; k.channel_count=u.pixel[3]; k.channels=u.channels; k.tex_gens=u.tex_gens;
    using Row=std::array<float,4>;
    for(uint32_t i=0;i<8;++i) if(k.coords>>i&1) {
        const auto* p=&u.post_rows[i*3]; const bool q=p[2]!=Row{0,0,1,0};
        if(u.tex_posts[i]&256) k.normalize|=1u<<i;
        if(q) k.post_q|=1u<<i;
        if(q || p[0]!=Row{1,0,0,0} || p[1]!=Row{0,1,0,0}) k.post|=1u<<i;
    }
    return k;
}
VertexCg vertex_cg(const VertexCgKey& key) {
    VertexCg result; std::string in,out,body; bool normal=false; uint32_t lights=0; const auto at=[](const char* name,uint32_t i) { return name+("["+number(i)+"]"); };
    const auto lit=[&](uint32_t channel) { return key.channels[channel]&2; }; const auto mask=[&](uint32_t control) { return (control>>2&15)|(control>>7&240); };
    const bool wanted[]={key.color0,key.color1};
    // One lighting equation gives the strength of a light; channels that share it share the text
    const auto strength=[&](uint32_t light,uint32_t control) {
        const uint32_t diffuse=control>>7&3,attenuation=control>>9&3; const std::string n=number(light); std::string s;
        if(attenuation==1) {
            const std::string distance=diffuse ? "normalize("+at("light_distance",light)+".xyz)" : at("light_distance",light)+".xyz";
            s="attenuation(float3(1.0,s"+n+",s"+n+"*s"+n+"),float3(1.0,s"+n+",s"+n+"*s"+n+"),"+at("light_cosine",light)+".xyz,"+distance+")";
        } else if(attenuation==3) s="attenuation(float3(1.0,p"+n+",p"+n+"*p"+n+"),float3(1.0,sqrt(l"+n+"),l"+n+"),"+at("light_cosine",light)+".xyz,"+at("light_distance",light)+".xyz)";
        if(diffuse) { const std::string cosine=diffuse==2 ? "max(0.0,c"+n+")" : "c"+n; s=s.empty() ? cosine : s+"*"+cosine; }
        return s.empty() ? std::string("1.0") : s;
    };
    const auto channel=[&](uint32_t c,uint32_t control,const char* lanes) {   // material * (ambient + lights)
        const std::string base="a_color"+number(c&1),material=(control&1 ? base : at("material",c&1))+lanes; if(control&1) (c&1 ? result.color1 : result.color0)=true;
        if(!(control&2)) return material;
        if(control&64) (c&1 ? result.color1 : result.color0)=true;
        std::string energy=(control&64 ? base : at("ambient",c&1))+lanes;
        for(uint32_t left=mask(control);left;left&=left-1) { const uint32_t l=uint32_t(std::countr_zero(left)); lights|=1u<<l; energy+="+"+at("light_color",l)+lanes+"*("+strength(l,control)+")"; }
        return material+"*saturate("+energy+")";
    };
    std::string colors;
    for(uint32_t c=0;c<2;++c) if(wanted[c]) {
        const std::string name="v_color"+number(c); out+="float4 out "+name+" : COLOR"+number(c)+", ";
        if(c>=key.channel_count) { colors+="    "+name+"=float4(0.0);\n"; continue; }
        const uint32_t color=key.channels[c],alpha=key.channels[c+2]; constexpr uint32_t whole=2|1|64|15<<2|3<<7|3<<9|15<<11;
        const bool one_equation=lit(c)||lit(c+2) ? (color&whole)==(alpha&whole) : (color&1)==(alpha&1);
        if(one_equation) colors+="    "+name+"="+channel(c,color,"")+";\n"; else colors+="    "+name+"=float4("+channel(c,color,".rgb")+","+channel(c,alpha,".a")+");\n";
    }
    for(uint32_t left=lights;left;left&=left-1) {   // delta, its squared length, direction, cosine to the normal, and the angles of the two attenuations
        const uint32_t l=uint32_t(std::countr_zero(left)); const std::string n=number(l); normal=true;
        body+="    float3 d"+n+"="+at("light_position",l)+".xyz-e.xyz; float l"+n+"=dot(d"+n+",d"+n+"); d"+n+"=l"+n+">0.0 ? d"+n+"/sqrt(l"+n+") : n; float c"+n+"=dot(d"+n+",n), s"+n+"=c"+n+"<0.0 ? 0.0 : max(0.0,dot(n,"+at("light_direction",l)+".xyz)), p"+n+"=max(0.0,dot(d"+n+","+at("light_direction",l)+".xyz));\n";
    }
    body+=colors; uint32_t free=0;
    for(uint32_t i=0;i<8;++i) if(key.coords>>i&1) {
        const uint32_t gen=key.tex_gens[i],source=gen>>7&31; const std::string n=number(i),row=number(i*3),row1=number(i*3+1),row2=number(i*3+2); std::string x="0.0,0.0,1.0";
        if((gen>>4&7) || (source>=2 && source<=4) || source>12) return {};
        if(source==0) x=gen&4 ? "a_position" : "a_position.xy,1.0"; else if(source==1) { result.normal=true; x=gen&4 ? "a_normal" : "a_normal.xy,1.0"; } else { result.uv|=1u<<(source-5); x="a_uv"+number(source-5)+",1.0"; }
        const bool q=gen&2,normalized=key.normalize>>i&1,projected=q || normalized || (key.post_q>>i&1); if(projected) result.projected|=1u<<i;
        out+=(projected ? "float3 out v_uv" : "float2 out v_uv")+n+" : TEXCOORD"+n+", "; free=i+1;
        body+="    float4 i"+n+"=float4("+x+",1.0); float3 t"+n+"=float3(dot(texture_rows["+row+"],i"+n+"),dot(texture_rows["+row1+"],i"+n+"),"+(q ? "dot(texture_rows["+row2+"],i"+n+")" : "1.0")+");\n";
        if(normalized) body+="    if(dot(t"+n+",t"+n+")>0.0) t"+n+"=normalize(t"+n+");\n";
        if(key.post>>i&1) body+="    float4 o"+n+"=float4(t"+n+",1.0); t"+n+"=float3(dot(post_rows["+row+"],o"+n+"),dot(post_rows["+row1+"],o"+n+"),"+(key.post_q>>i&1 ? "dot(post_rows["+row2+"],o"+n+")" : "t"+n+".z")+");\n";
        body+="    v_uv"+n+"=t"+n+(projected ? "" : ".xy")+";\n";
    }
    if(key.fog) { out+="float2 out v_fog : TEXCOORD"+number(free)+", "; body+="    v_fog=float2(dot(fog_rows[0],e.zw),dot(fog_rows[1],e.zw));\n"; }
    std::string head;
    if(body.find("attenuation(")!=std::string::npos) head="float attenuation(float3 a, float3 d, float3 cosine, float3 distance) { float k=dot(distance,d); return k>0.0 ? max(0.0,dot(cosine,a))/k : 0.0; }\n";
    if(normal) result.normal=true;
    in="float3 a_position, "; if(result.normal) in+="float3 a_normal, "; for(uint32_t i=0;i<8;++i) if(result.uv>>i&1) in+="float2 a_uv"+number(i)+", ";
    if(result.color0) in+="float4 a_color0, ";
    if(result.color1) in+="float4 a_color1, "; if(key.indexed) in+="float a_row, ";
    head+="void main("+in+"uniform float4 projection[4], uniform float4 position_rows["+(key.indexed ? "64" : "3")+"], uniform float4 normal_rows["+(key.indexed ? "32" : "3")+"], uniform float4 material[2], uniform float4 ambient[2], "
        "uniform float4 light_color[8], uniform float4 light_cosine[8], uniform float4 light_distance[8], uniform float4 light_position[8], uniform float4 light_direction[8], uniform float4 texture_rows[24], uniform float4 post_rows[24], uniform float2 fog_rows[2], "
        +out+"float4 out v_position : POSITION) {\n    float4 a=float4(a_position,1.0);\n";
    const auto rows=[&](const char* name,const char* first,const char* v,const char* lanes) { std::string s; for(int i=0;i<3;++i) s+=std::string(i ? ",dot(" : "dot(")+name+"["+(key.indexed ? std::string(first)+(i ? "_"+number(uint32_t(i)) : "") : number(uint32_t(i)))+"]"+lanes+","+v+")"; return s; };
    if(key.indexed) head+="    int r=int(floor(a_row+0.5)), r_1=int(floor(a_row+1.5)), r_2=int(floor(a_row+2.5));\n";   // the console's chip reads a wrong row for r+1 and r+2, an emulator does not
    head+="    float4 e=float4("+rows("position_rows","r","a","")+",1.0);\n    v_position=float4(dot(projection[0],e),dot(projection[1],e),dot(projection[2],e),dot(projection[3],e));\n";
    if(normal) {   // the normal matrices have 32 rows
        if(key.normals) { if(key.indexed) head+="    int m=r>=32 ? r-32 : r, m_1=r_1>=32 ? r_1-32 : r_1, m_2=r_2>=32 ? r_2-32 : r_2;\n"; head+="    float3 n=float3("+rows("normal_rows","m","a_normal",".xyz")+");\n"; } else head+="    float3 n=a_normal;\n";
        head+="    if(dot(n,n)>0.0) n=normalize(n);\n";
    }
    result.source=head+body+"}\n"; return result;
}
BufferedCg buffered_cg(const std::string& source,bool vertex) {
    struct Member { const char* name; uint32_t buffer,at; const char* lanes; };
    static constexpr Member vertices[]={{"projection",0,0,""},{"fog_rows",0,4,".xy"},{"position_rows",1,0,""},{"normal_rows",2,0,""},{"material",3,0,""},{"ambient",3,2,""},{"light_color",3,4,""},{"light_cosine",3,12,""},{"light_distance",3,20,""},
        {"light_position",3,28,""},{"light_direction",3,36,""},{"texture_rows",4,0,""},{"post_rows",4,24,""}},
        fragments[]={{"reg",0,0,""},{"reg_low",0,4,""},{"konst",0,8,""},{"alpha_reference",1,0,".xy"},{"fog_offset",1,0,".z"},{"fixed_alpha",1,0,".w"},{"fog_color",1,1,".xyz"},{"map_size",1,2,".xy"},{"ind_matrix",1,10,""},{"ind_scale",1,16,""}};
    static constexpr const char *vertex_names[]={"own","rows","normals","colors","coords"},*fragment_names[]={"registers","few"}; const std::span<const Member> members=vertex ? std::span<const Member>(vertices) : std::span<const Member>(fragments); const auto names=vertex ? vertex_names : fragment_names;
    uint32_t sizes[]={6,3,3,44,48}; if(!vertex) sizes[0]=12,sizes[1]=20;
    BufferedCg result; std::string out; const auto word=[](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c=='_'; };
    for(size_t i=0;i<source.size();) {
        if(!word(source[i])) { out+=source[i++]; continue; }
        size_t end=i; while(end<source.size() && word(source[end])) ++end; const std::string text=source.substr(i,end-i);
        if(text=="uniform" && source.compare(i,16,"uniform sampler2")) {   // a parameter of main: gone, with the comma after it or before it
            size_t close=i; while(source[close]!=',' && source[close]!=')') ++close; const std::string parameter=source.substr(i,close-i);
            for(uint32_t b=1;b<3 && vertex;++b) if(parameter.find(b==1 ? "position_rows[64]" : "normal_rows[32]")!=std::string::npos) sizes[b]=b==1 ? 64 : 32;
            if(source[close]==',') i=close+2; else { while(!out.empty() && (out.back()==' ' || out.back()==',')) out.pop_back(); i=close; }
            continue;
        }
        const auto m=std::ranges::find_if(members,[&](const Member& x) { return text==x.name; }); i=end; if(m==members.end()) { out+=text; continue; }
        result.used|=1u<<m->buffer; std::string index="0"; if(i<source.size() && source[i]=='[') { const size_t close=source.find(']',i); index=source.substr(i+1,close-i-1); i=close+1; }
        out+=std::string("b_")+names[m->buffer]+".v["+(std::isdigit(static_cast<unsigned char>(index[0])) ? number(m->at+uint32_t(std::stoul(index))) : index)+"]"+m->lanes;   // the arrays with a computed index start at 0
    }
    for(uint32_t b=0;b<(vertex ? 5u : 2u);++b) if(result.used>>b&1) result.source+=std::string("uniform b_")+names[b]+" { float4 v["+number(sizes[b])+"]; } b_"+names[b]+" : BUFFER["+number(b)+"];\n";
    result.source+=out; return result;
}
std::array<std::array<float,2>,2> fog_rows(const gx::DrawUniform& u,const gx::Projection& p) {
    const uint32_t v=u.fog[0]; const double a=std::bit_cast<float>((v>>19&1)<<31|(v>>11&255)<<23|(v&2047)<<12);
    const double z[2]={p[2][2],p[2][3]},w[2]={p[3][2],p[3][3]}; std::array<std::array<float,2>,2> r{};   // GX's projections take nothing from x and y here
    for(int i=0;i<2;++i) {
        if(u.fog[3]>>20&1) { r[0][i]=float(a*z[i]*(16777215.0/16777216.0)); r[1][i]=float(w[i]); }
        else { r[0][i]=float(a*w[i]); r[1][i]=float((double(int32_t(u.fog[1]))*w[i]-z[i]*std::ldexp(16777215.0,-int(u.fog[2]&31)))/16777216.0); }
    }
    return r;
}
}
