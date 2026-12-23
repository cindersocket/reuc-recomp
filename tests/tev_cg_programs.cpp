// Writes the generated Cg programs (renderer/tev_cg.h) of random materials as C++ for test_tev_cg: clang's vector types have Cg's lanes, tests/test_tev_cg.cpp has the rest.
#include "../tools/tev_check/reference.h"
#include <cstdio>
#include <string>
int main(int argc,char** argv) {
    FILE* f=argc>1 ? std::fopen(argv[1],"w") : nullptr; if(!f) return 1;
    std::mt19937 rng(20261223); constexpr int count=1500;
    const auto replace=[](std::string& s,const std::string& a,const std::string& b) { for(size_t at=0;(at=s.find(a,at))!=std::string::npos;at+=b.size()) s.replace(at,a.size(),b); };
    for(int i=0;i<count;++i) {
        std::string s=uc::tev_cg(tev_check::random_material(rng)).source; const size_t from=s.find("float4 main("),to=s.find(") : COLOR {"); if(from==std::string::npos || to==std::string::npos) return 1;
        s.replace(from,to+11-from,"float4 run() {\n"); replace(s,"float4(","make4("); replace(s,"float3(","make3(");
        for(size_t at=0;at<s.size();++at) if(s[at]=='.' && at+1<s.size() && isdigit(s[at+1])) { ++at; while(at<s.size() && isdigit(s[at])) ++at; s.insert(at,"f"); }   // Cg's constants are floats
        std::fprintf(f,"namespace m%d {\n%s}\n",i,s.c_str());
    }
    std::fprintf(f,"constexpr Program programs[]={"); for(int i=0;i<count;++i) std::fprintf(f,"m%d::run,",i); std::fprintf(f,"};\n"); return std::fclose(f) ? 1 : 0;
}
