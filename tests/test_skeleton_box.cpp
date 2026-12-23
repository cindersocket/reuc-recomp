// hle_SkeletonBox (runtime/hle/game_math.cpp) remembers the original's answer for a model file. The original here is a stand-in that sums every byte of the file it may
// read, so any change that goes unnoticed gives a wrong answer.
#include "check.h"
#include "dispatch.h"
#include "ppc_fixture.h"
#include "sched.h"
#include "hle/os.h"
#include <cstring>
void hle_SkeletonBox(ppc::Ctx&);
void hle_BoneMatrix(ppc::Ctx&);
namespace {
constexpr uint32_t model=0x80100000,file=0x90200000,list=file+0x40,box=0x80300000,bones=file+0x1000;
constexpr uint32_t count=5,stride=0xD0,polls=37;
unsigned runs=0;
void original(ppc::Ctx& c) {
    ++runs;
    CHECK(c.r[1]==0x80400000-416);
    const uint32_t at=ppc::rd32(c,c.r[3]+232),out=c.r[4]; uint32_t sum=0;
    const uint32_t nodes=at+ppc::rd32(c,at+20),n=ppc::rd32(c,nodes+4);
    for(uint32_t i=0;i<n;++i) for(uint32_t bone=nodes+ppc::rd32(c,nodes+(i+1)*16+20);;) {
        for(uint32_t k=32;k<96;k+=4) sum=sum*31+ppc::rd32(c,bone+k);
        const uint32_t parent=ppc::rd32(c,bone+92); if(!parent) break; bone+=parent;
    }
    for(uint32_t i=0;i<6;++i) ppc::wr32(c,out+4*i,sum+i);
    c.poll_count+=polls; c.r[1]+=416;
}
uint32_t ask(ppc::Ctx& c) {
    c.r[1]=0x80400000; c.r[3]=model; c.r[4]=box; ppc::wr32(c,box,0); hle_SkeletonBox(c);
    CHECK(c.r[1]==0x80400000);
    for(uint32_t i=1;i<6;++i) CHECK(ppc::rd32(c,box+4*i)==ppc::rd32(c,box)+i);
    return ppc::rd32(c,box);
}
void bone_matrices(ppc::Ctx& c) {   // against the definition: rows to columns, the fourth row, the translation scaled
    constexpr uint32_t pose=0x80110000,holder=0x80111000,inner=0x80112000,out=0x80310000;
    c.r[2]=0x80520000; ppc::wrf32(c,c.r[2]-32684,.1f); ppc::wrf32(c,c.r[2]-26240,1);
    for(uint32_t i=0;i<3;++i) ppc::wrf32(c,0x804B3988+4*i,0);
    ppc::wr32(c,pose+8,holder); ppc::wr32(c,holder+8,inner); ppc::wr32(c,inner+232,file);
    for(uint32_t bank:{0x80130000u,0xE0000100u}) for(uint32_t poll:{0u,2046u}) for(uint32_t first:{0u,1u}) {
        ppc::wr32(c,pose+(first ? 12 : 16),bank); ppc::wr32(c,bones+3*stride+16,7);
        float in[12]; for(int i=0;i<12;++i) { in[i]=float(i*1.7-3.3); ppc::wrf32(c,bank+7*48+4*i,in[i]); }
        c.r[1]=0x80400000; c.r[3]=out; c.r[4]=pose; c.r[5]=3; c.r[6]=first; c.poll_count=poll; hle_BoneMatrix(c);
        CHECK(c.poll_count==poll+3 && c.r[1]==0x80400000);
        for(int row=0;row<4;++row) for(int column=0;column<4;++column) {
            const float expected=column==3 ? (row==3 ? 1.f : 0.f) : row==3 ? float(in[4*column+3]*.1f) : in[4*column+row];
            CHECK(ppc::rdf32(c,out+16*row+4*column)==expected);
        }
    }
}
}
int main() {
    Fix f; auto& c=f.c;
    const uc::FnEntry table[]={{0x800A01FC,original}};
    uc::dispatch_init(table,1,0x800A01FC,0x800A0200);
    uc::Sched s(c.mem); s.set_deterministic(true); uc::os_hle_init(s,c.mem,0x817F0000);
    ppc::wr32(c,model+232,file); ppc::wr32(c,file+20,list-file); ppc::wr32(c,list+4,count);
    for(uint32_t i=0;i<count;++i) {
        const uint32_t bone=bones+i*stride; ppc::wr32(c,list+(i+1)*16+20,bone-list);
        for(uint32_t k=32;k<92;k+=4) ppc::wr32(c,bone+k,i*1000+k);
        ppc::wr32(c,bone+92,i ? 0u-stride : 0u);   // each hangs on the one before
    }
    const uint32_t first=ask(c); CHECK(runs==1);
    const uint32_t before=c.poll_count; CHECK(ask(c)==first && runs==1 && c.poll_count==before+polls);
    // Every word that counts: a change must reach the original, and going back must give the old answer.
    for(uint32_t i=0;i<count;++i) for(uint32_t k=32;k<92;k+=4) {
        const uint32_t at=bones+i*stride+k,old=ppc::rd32(c,at),was=runs;
        ppc::wr32(c,at,old^1); CHECK(ask(c)!=first && runs==was+1); ppc::wr32(c,at,old); CHECK(ask(c)==first);
    }
    uint32_t was=runs; ppc::wr32(c,bones+4*stride+92,0u-2*stride); CHECK(ask(c)!=first && runs==was+1);   // another parent
    ppc::wr32(c,bones+4*stride+92,0u-stride); CHECK(ask(c)==first);
    was=runs; ppc::wr32(c,list+4,count-1); CHECK(ask(c)!=first && runs==was+1); ppc::wr32(c,list+4,count); CHECK(ask(c)==first);
    was=runs; ppc::wr32(c,list+5*16+20,bones-list); CHECK(ask(c)!=first && runs==was+1); ppc::wr32(c,list+5*16+20,bones+4*stride-list); CHECK(ask(c)==first);
    // A parent outside the dictionary is watched too.
    constexpr uint32_t outside=bones+0x2000; for(uint32_t k=32;k<96;k+=4) ppc::wr32(c,outside+k,k==92 ? 0 : 5*k);
    ppc::wr32(c,bones+92,outside-bones); const uint32_t hung=ask(c); was=runs; CHECK(ask(c)==hung && runs==was);
    ppc::wr32(c,outside+40,1); CHECK(ask(c)!=hung && runs==was+1);
    c.poll_count=2047-polls+1; was=runs; const uint32_t crossed=ask(c); CHECK(ask(c)==crossed && runs==was && c.poll_count==2048+polls);   // with the safe point inside
    bone_matrices(c);
    std::puts("test_skeleton_box: ok");
}
