// Writes the generated Cg programs (renderer/tev_cg.h) of random materials as C++ for test_tev_cg: clang's vector types have Cg's lanes, tests/test_tev_cg.cpp has the rest.
#include "../tools/tev_check/reference.h"
#include <cstdio>
#include <string>
int main(int argc,char** argv) {
    FILE* f=argc>1 ? std::fopen(argv[1],"w") : nullptr; if(!f) return 1;
    std::mt19937 rng(20261223); constexpr int count=1500,moving=700;
    const auto replace=[](std::string& s,const std::string& a,const std::string& b) { for(size_t at=0;(at=s.find(a,at))!=std::string::npos;at+=b.size()) s.replace(at,a.size(),b); };
    const auto buffered=[&](const std::string& source,bool vertex) { std::string s=uc::buffered_cg(source,vertex).source; for(size_t at;(at=s.find("uniform b_"))!=std::string::npos;) s.erase(at,s.find('\n',at)+1-at); return s; };   // the test declares the blocks
    const auto constants=[](std::string& s) { for(size_t at=0;at<s.size();++at) if(s[at]=='.' && at+1<s.size() && isdigit(s[at+1])) { ++at; while(at<s.size() && isdigit(s[at])) ++at; s.insert(at,"f"); } };   // Cg's are floats
    for(int i=0;i<count+moving;++i) {   // the last ones have indirect stages
        std::string s=buffered(uc::tev_cg(i<count ? tev_check::random_material(rng) : tev_check::random_moving(rng)).source,false); const size_t from=s.find("float4 main("),to=s.find(") : COLOR {"); if(from==std::string::npos || to==std::string::npos) return 1;
        s.replace(from,to+11-from,"float4 run() {\n"); replace(s,"float2(","make2("); replace(s,"float4(","make4("); replace(s,"float3(","make3(");
        constants(s);
        std::fprintf(f,"namespace m%d { using namespace pixels;\n%s}\n",i,s.c_str());
    }
    std::fprintf(f,"constexpr Program programs[]={"); for(int i=0;i<count+moving;++i) std::fprintf(f,"m%d::run,",i); std::fprintf(f,"};\nconstexpr size_t kMoving=%d;\n",count);
    std::mt19937 shape(5),values(6); constexpr int vertices=600;
    for(int i=0;i<vertices;++i) {
        const auto setup=tev_check::random_setup(shape,values); uc::TevCg fragment; fragment.coords=shape()&255; fragment.color0=shape()%8; fragment.color1=shape()%2; fragment.fog=shape()%2;
        std::string s=buffered(uc::vertex_cg(uc::vertex_cg_key(setup.uniforms,fragment,i%2,true)).source,true); const size_t from=s.find("void main("),to=s.find(") {",from); if(from==std::string::npos || to==std::string::npos) return 1;
        s.replace(from,to+3-from,"void run() {"); for(const char* v:{"2","3","4"}) replace(s,"float"+std::string(v)+"(",std::string("make")+v+"("); constants(s); std::fprintf(f,"namespace v%d { using namespace vertex;\n%s}\n",i,s.c_str());
    }
    std::fprintf(f,"constexpr void(*vertex_programs[])()={"); for(int i=0;i<vertices;++i) std::fprintf(f,"v%d::run,",i); std::fprintf(f,"};\n");
    return std::fclose(f) ? 1 : 0;
}
