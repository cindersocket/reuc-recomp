#include "tev_cg.h"
#include <algorithm>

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
        for(uint32_t i=0;i<m_.stages;++i) if(m_.stage[i].indirect) return result;
        registers_.color.fill(true); registers_.alpha.fill(true); registers_.color_start.fill(true); registers_.alpha_start.fill(true);
        for(uint32_t i=0;i<m_.stages;++i) stage(i);
        const auto& last=m_.stage[m_.stages-1];
        body_+="    float4 result=float4(r"+number((last.color>>22)&3)+".rgb,r"+number((last.alpha>>22)&3)+".a);\n";
        alpha_test(); fog();
        body_+="    return result;\n}\n";
        result.maps=maps_; result.coords=coords_; result.color0=color_[0]; result.color1=color_[1]; result.fog=fog_;
        std::string head;
        if(compare_) head+="float3 q3(float3 v) { return fmod(floor(v*255.0+0.5)+1024.0,256.0); }\nfloat q1(float v) { return fmod(floor(v*255.0+0.5)+1024.0,256.0); }\n";
        head+="float4 main(";
        uint32_t free=0;
        for(uint32_t i=0;i<8;++i) if(coords_>>i&1) { head+="float2 v_uv"+number(i)+" : TEXCOORD"+number(i)+", "; free=i+1; }
        for(uint32_t i=0;i<2;++i) if(color_[i]) head+="float4 v_color"+number(i)+" : COLOR"+number(i)+", ";
        if(fog_) head+="float2 v_fog : TEXCOORD"+number(free)+", ";
        for(uint32_t i=0;i<8;++i) if(maps_>>i&1) head+="uniform sampler2D map"+number(i)+", ";
        head+="uniform float4 reg[4], uniform float4 reg_low[4], uniform float4 konst[4], uniform float2 alpha_reference, uniform float fog_offset, uniform float3 fog_color) : COLOR {\n";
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
    void stage(uint32_t index) {
        const auto& s=m_.stage[index]; const std::string n=number(index),tex="t"+n;
        const uint32_t ce=s.color,ae=s.alpha;
        const auto reads=[&](uint32_t color_first,uint32_t alpha_source) {
            for(int i=0;i<4;++i) { const uint32_t c=ce>>(i*4)&15; if(c==color_first || c==color_first+1) return true; if((ae>>(4+i*3)&7)==alpha_source) return true; } return false;
        };
        if(reads(8,4)) {
            std::string value="float4(1.0)";
            if(s.order&64) { const uint32_t map=s.order&7,coord=s.order>>3&7; maps_|=1u<<map; coords_|=1u<<coord; value="tex2D(map"+number(map)+",v_uv"+number(coord)+")"+swizzle(m_.swaps[ae>>2&3]); }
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
    Registers registers_{}; std::string body_; uint32_t maps_=0,coords_=0; std::array<bool,2> color_{}; bool fog_=false,compare_=false;
};
}
TevCg tev_cg(const TevCgKey& key) { return Writer(key).run(); }
}
