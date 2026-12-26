// Game-specific matrix fast paths, separate from the established SDK math code.
#include "lowmem.h"
#include "gx_write_watch.h"
#include "ppc_rt.h"
#include "dispatch.h"
#include "gx_stream.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <unordered_map>
#include <vector>
using ppc::Ctx;
void hle_Leaf_80394374(Ctx&);
void hle_Leaf_80235294(Ctx&);
void hle_Leaf_80138B1C(Ctx&);
void hle_MatrixTranspose4(Ctx&);
void hle_OSPanic(Ctx&);
namespace {
const bool euler_off=std::getenv("UC_EULER_FINISH_OFF")!=nullptr;
const bool sincos_off=std::getenv("UC_SINCOS_FAST_OFF") || std::getenv("UC_LEAF_OFF") || std::getenv("UC_LEAF_VERIFY");
inline bool ram(uint32_t p,uint32_t n) {
    return p-0x80000000u<=0x01800000u-n || p-0x90000000u<=0x04000000u-n;
}
inline double number(Ctx& c,uint32_t address) {
    const uint32_t bits=ppc::rd32_ram(c,address); float value; std::memcpy(&value,&bits,4); return value;
}
inline double rounded(double value) { return ppc::rnd_s(value); }
inline void put(uint8_t* dst,double value) {
    const float f=float(value); uint32_t bits; std::memcpy(&bits,&f,4);
    bits=_byteswap_ulong(bits); std::memcpy(dst,&bits,4);
}
#ifndef UC_TRACE_MEM
inline void write_euler(Ctx& c,uint32_t out,const double* values,double zero) {
    const double a=values[0],b=values[1],d=values[2],e=values[3],f=values[4],g=values[5];
    const double ga=rounded(g*a),fb=rounded(f*b),fa=rounded(f*a),gb=rounded(g*b);
    const double result=rounded(fa+rounded(gb*e));
    // This bounded core has no guest safe point and writes the complete matrix.
    gx::note_write_range(out,48);
    auto* dst=ppc::hp(c,out);
    put(dst+32,-e); put(dst,rounded(a*d)); put(dst+16,rounded(b*d));
    put(dst+36,rounded(d*g)); put(dst+40,rounded(d*f));
    put(dst+4,rounded(rounded(ga*e)-fb)); put(dst+24,rounded(rounded(fb*e)-ga));
    put(dst+8,rounded(gb+rounded(fa*e)));
    put(dst+12,zero); put(dst+28,zero); put(dst+44,zero); put(dst+20,result);
    c.r[3]=out;
    const double regs[6]={zero,result,gb,b,g,fa};
    for(unsigned i=0;i<6;++i) c.f[i]=c.ps1[i]=regs[i];
}
bool euler_fast(Ctx& c) {
    const uint32_t out=c.r[31],sp=c.r[1],constant=c.r[2]-4888;
    if(euler_off || !ram(out,48) || !ram(sp,88) || !ram(constant,4)
        || (out<sp+88 && sp<out+48)) return false;
    const auto* angles=ppc::hp(c,sp+8);
    double values[6];
    #pragma GCC unroll 6
    for(unsigned i=0;i<6;++i) {
        uint32_t bytes;
        std::memcpy(&bytes,angles+4*i,4);
        const uint32_t bits=_byteswap_ulong(bytes);
        if((bits&0x7FFFFFFFu)>0x3F800000u) return false;
        float value; std::memcpy(&value,&bits,4); values[i]=value;
    }
    write_euler(c,out,values,number(c,constant));
    return true;
}
bool sincos_bounded(Ctx& c) {
    const uint32_t sp=c.r[1]-16,constants=c.r[2]-4936;
    if(sincos_off || c.gqr[3]!=0x00050005 || !ram(sp,16) || !ram(constants,8)
        || !ram(c.r[3],4) || !ram(c.r[4],4) || (sp<constants+8 && constants<sp+16)) return false;
    const double magnitude=std::fabs(c.f[1]),period=number(c,constants);
    // The original loop and all its polls stay in the fallback.
    if(!std::isfinite(period) || !(magnitude<period) || !(magnitude<65536)) return false;
    const uint16_t index=uint16_t(magnitude);
    const uint32_t offset=(index&255u)*16,table=0x80435E38u+offset;
    if(sp<table+16 && table<sp+16) return false;
    const auto* row=ppc::hp(c,table);
    double values[4];
    #pragma GCC unroll 4
    for(unsigned i=0;i<4;++i) {
        uint32_t bytes;
        std::memcpy(&bytes,row+4*i,4);
        const uint32_t bits=_byteswap_ulong(bytes);
        if((bits&0x7FFFFFFFu)>0x3F800000u) return false;
        float value; std::memcpy(&value,&bits,4); values[i]=value;
    }
    const double zero=number(c,constants+4),fraction=rounded(magnitude-index);
    const double sine_part=rounded(fraction*values[2]),cosine_part=rounded(fraction*values[3]);
    const double sine=rounded(values[0]+sine_part),cosine=rounded(values[1]+cosine_part);
    ppc::op_stwu(c,1,1,-16);
    // The two halfwords span at most two pages. Preserve the gap between them.
    gx::note_write_range(sp+8,6);
    const uint16_t encoded=_byteswap_ushort(index);
    auto* stack=ppc::hp(c,sp);
    std::memcpy(stack+12,&encoded,2);
    std::memcpy(stack+8,&encoded,2);
    c.f[0]=zero; ppc::op_fcmpo(c,0,1,0);
    c.r[0]=offset; c.r[5]=table; c.r[6]=0x80435E38u;
    c.f[0]=c.ps1[0]=cosine; c.f[1]=c.ps1[1]=cosine_part;
    c.f[2]=ppc::crbit(c,0)?-sine:sine; c.ps1[2]=sine;
    c.f[3]=c.ps1[3]=sine_part; c.f[4]=c.ps1[4]=fraction;
    ppc::op_stfs(c,2,3,0); ppc::op_stfs(c,0,4,0); ppc::op_addi(c,1,1,16);
    return true;
}
#endif
void euler_core(Ctx& c) {
#ifndef UC_TRACE_MEM
    if(euler_fast(c)) return;
#endif
    using namespace ppc;
    op_lfs(c,1,1,20); op_or(c,31,3,31,false); op_lfs(c,0,2,-4888);
    op_fneg(c,1,1,false); op_stfs(c,1,31,32);
    op_lfs(c,2,1,8); op_lfs(c,1,1,16); op_fmuls(c,1,2,1,false); op_stfs(c,1,31,0);
    op_lfs(c,2,1,12); op_lfs(c,1,1,16); op_fmuls(c,1,2,1,false); op_stfs(c,1,31,16);
    op_lfs(c,2,1,16); op_lfs(c,1,1,28); op_fmuls(c,1,2,1,false); op_stfs(c,1,31,36);
    op_lfs(c,2,1,16); op_lfs(c,1,1,24); op_fmuls(c,1,2,1,false); op_stfs(c,1,31,40);
    op_lfs(c,2,1,28); op_lfs(c,1,1,8); op_lfs(c,4,1,24); op_fmuls(c,5,2,1,false);
    op_lfs(c,3,1,12); op_lfs(c,1,1,20); op_fmuls(c,2,4,3,false);
    op_fmuls(c,1,5,1,false); op_fsubs(c,1,1,2,false); op_stfs(c,1,31,4);
    op_lfs(c,1,1,20); op_fmuls(c,1,2,1,false); op_fsubs(c,1,1,5,false); op_stfs(c,1,31,24);
    op_lfs(c,2,1,24); op_lfs(c,1,1,8); op_lfs(c,4,1,28); op_fmuls(c,5,2,1,false);
    op_lfs(c,3,1,12); op_lfs(c,1,1,20); op_fmuls(c,2,4,3,false);
    op_fmuls(c,1,5,1,false); op_fadds(c,1,2,1,false); op_stfs(c,1,31,8);
    op_lfs(c,1,1,20); op_fmuls(c,1,2,1,false); op_stfs(c,0,31,12); op_stfs(c,0,31,28);
    op_fadds(c,1,5,1,false); op_stfs(c,0,31,44); op_stfs(c,1,31,20);
}
}
void hle_MatrixEulerFinish(Ctx& c) {
    euler_core(c);
    ppc::op_psq_l(c,31,1,72,0,0); ppc::op_lfd(c,31,1,64);
    ppc::op_psq_l(c,30,1,56,0,0); ppc::op_lfd(c,30,1,48);
    ppc::op_lwz(c,31,1,44); ppc::op_lwz(c,0,1,84); ppc::op_mtspr(c,0,8); ppc::op_addi(c,1,1,80);
}
void hle_SinCosFIdx(Ctx& c) {
#ifndef UC_TRACE_MEM
    if(sincos_bounded(c)) return;
#endif
    hle_Leaf_80394374(c);
}

// 8002F930: one bone of an animated model as a 4x4 matrix. r3 output, r4 the model's pose (+8 model, +12 and +16 two banks of 3x4 matrices), r5 the bone's number in
// the model's dictionary, r6 which bank. The original copies the 3x4 matrix, adds a fourth row, transposes in place and scales the translation, each step through memory.
// Used by the Vita translation only (project/vita.cfg): the caller sees the matrix; the frame below the stack pointer and the volatile registers are left alone.
namespace {
constexpr uint32_t kBoneFourthRow=0x804B3988;   // 0 0 0; the last element is at r2-26240
#ifndef UC_TRACE_MEM
inline bool locked_cache(uint32_t p,uint32_t n) { return p-0xE0000000u<=0x4000u-n; }   // the game keeps its current matrices there
bool bone_fast(Ctx& c,uint32_t out,uint32_t source) {
    const uint32_t scale_at=c.r[2]-32684,one_at=c.r[2]-26240;
    if(((out|source)&3) || !ram(out,64) || !(ram(source,48) || locked_cache(source,48)) || !ram(scale_at,4) || !ram(one_at,4) || (source<out+64 && out<source+48)) return false;
    if((c.poll_count&0x7FFu)+3>0x7FFu) return false;   // the copy loop's safe point falls in this call
    uint32_t in[12],m[16];   // as stored: only the translation is computed with
    std::memcpy(in,ppc::hp(c,source),48);
    const float scale=std::bit_cast<float>(ppc::rd32_ram(c,scale_at));
    const uint8_t* const row=ppc::hp(c,kBoneFourthRow);
    for(unsigned i=0;i<3;++i) {
        m[i]=in[4*i]; m[4+i]=in[4*i+1]; m[8+i]=in[4*i+2];
        m[12+i]=_byteswap_ulong(std::bit_cast<uint32_t>(std::bit_cast<float>(uint32_t(_byteswap_ulong(in[4*i+3])))*scale));
        std::memcpy(&m[4*i+3],row+4*i,4);
    }
    std::memcpy(&m[15],ppc::hp(c,one_at),4);
    gx::note_write_range(out,64);
    std::memcpy(ppc::hp(c,out),m,64);
    c.poll_count+=3;
    return true;
}
#endif
void bone_steps(Ctx& c,uint32_t out,uint32_t source,bool through_stack) {   // the original's steps
    using namespace ppc;
    const uint32_t lr=c.lr;
    op_stwu(c,1,1,-80);
    if(through_stack) { for(uint32_t i=0;i<48;i+=4) wr32(c,c.r[1]+16+i,rd32(c,source+i)); source=c.r[1]+16; }
    c.r[3]=out; c.r[4]=source; c.r[5]=48; c.lr=0x8002FA2C; hle_Leaf_80235294(c);
    c.r[3]=out; c.r[4]=kBoneFourthRow; c.lr=0x8002FA3C; hle_Leaf_80138B1C(c);
    c.r[3]=out; c.lr=0x8002FA44; hle_MatrixTranspose4(c);
    c.r[3]=out; op_lfs(c,3,2,-32684);
    for(int i=0;i<3;++i) { op_lfs(c,2,3,48+4*i); op_fmuls(c,2,2,3,false); op_stfs(c,2,3,48+4*i); }
    c.r[1]+=80; c.lr=lr;
}
const bool bone_check=std::getenv("UC_BONE_CHECK")!=nullptr;   // compute both ways, compare every matrix, report at the end
std::atomic<uint64_t> bone_calls{0},bone_slow{0},bone_wrong{0};
}
void hle_BoneMatrix(Ctx& c) {
    const uint32_t out=c.r[3],pose=c.r[4],bone=c.r[5]; const bool first=c.r[6]!=0;
    const uint32_t file=ppc::rd32(c,ppc::rd32(c,ppc::rd32(c,pose+8)+8)+232);   // the lookup is 80365C28
    const uint32_t list=ppc::rd32(c,file+20);
    const uint32_t entry=list ? ppc::rd32(c,file+list+((bone+1)<<4)+20) : 0;
    if(!entry) {   // the original's assertion; it does not come back
        c.r[3]=0x803F1920; c.r[4]=80; c.r[5]=0x803F1900; hle_OSPanic(c); return;
    }
    const uint32_t source=ppc::rd32(c,pose+(first ? 12 : 16))+ppc::rd32(c,file+list+entry+16)*48;
#ifndef UC_TRACE_MEM
    if(bone_check) {
        static const bool report=std::atexit([] { std::fprintf(stderr,"[bone-check] %llu matrices, %llu by the slow path, %llu wrong\n",(unsigned long long)bone_calls,(unsigned long long)bone_slow,(unsigned long long)bone_wrong); })==0;
        (void)report; ++bone_calls;
        uint8_t before[64],fast[64]; const uint32_t polls=c.poll_count;
        const bool possible=ram(out,64); if(possible) std::memcpy(before,ppc::hp(c,out),64);
        const bool done=possible && bone_fast(c,out,source);
        const uint32_t fast_polls=c.poll_count;
        if(done) { std::memcpy(fast,ppc::hp(c,out),64); std::memcpy(ppc::hp(c,out),before,64); c.poll_count=polls; } else ++bone_slow;
        bone_steps(c,out,source,first);
        if(done && (std::memcmp(fast,ppc::hp(c,out),64)!=0 || fast_polls!=c.poll_count)) ++bone_wrong;
        return;
    }
    if(bone_fast(c,out,source)) { c.r[3]=out; return; }
#endif
    bone_steps(c,out,source,first);
}

// 800A01F8: the box around a model's skeleton at rest. r3 the model (+232 its file), r4 the box (6 floats). For every bone the original walks up to the root and rebuilds
// the matrix of each bone on the way; it reads only the bones in the file and writes only the box and its own frame. The answer is remembered for each file, together with
// the bytes it was made from, which are compared on every use. A new or changed file goes through the original code (entered after its first instruction).
// Used by the Vita translation only (project/vita.cfg).
namespace {
constexpr uint32_t kSkeletonBoxBody=0x800A01FC,kBoneAt=32,kBoneBytes=64;   // of a bone: scale, rotation, translation, box (each 3 floats, the box 6), offset of the parent
struct SkeletonBox {
    uint32_t list=0,count=0,polls=0;
    std::vector<uint32_t> entries;   // the dictionary's offsets
    std::vector<uint32_t> bones;     // addresses: the bones of the dictionary, and every parent they reach
    std::vector<uint8_t> bytes;
    uint8_t box[24]{};
};
std::unordered_map<uint32_t,SkeletonBox> skeleton_boxes;   // by the file's address; guest baton only
const bool skeleton_check=std::getenv("UC_BONE_CHECK")!=nullptr;
uint64_t skeleton_hits=0,skeleton_misses=0,skeleton_wrong=0;
#ifndef UC_TRACE_MEM
bool skeleton_read(Ctx& c,uint32_t file,SkeletonBox& s) {   // false: not a layout to remember
    if(!ram(file,24) || !(s.list=ppc::rd32_ram(c,file+20))) return false;
    const uint32_t list=file+s.list;
    if(!ram(list,8)) return false;
    s.count=ppc::rd32_ram(c,list+4);
    if(!s.count || s.count>1024 || !ram(list,(s.count+1)*16+24)) return false;
    for(uint32_t i=0;i<s.count;++i) {
        const uint32_t entry=ppc::rd32_ram(c,list+(i+1)*16+20);
        if(!entry) return false;
        s.entries.push_back(entry);
        for(uint32_t bone=list+entry;;) {
            if((bone&3) || !ram(bone,kBoneAt+kBoneBytes)) return false;
            if(std::find(s.bones.begin(),s.bones.end(),bone)!=s.bones.end()) break;   // so are its parents
            s.bones.push_back(bone);
            const uint8_t* const at=ppc::hp(c,bone+kBoneAt);
            s.bytes.insert(s.bytes.end(),at,at+kBoneBytes);
            const uint32_t parent=ppc::rd32_ram(c,bone+92);
            if(!parent) break;
            bone+=parent;
        }
    }
    return true;
}
bool skeleton_same(Ctx& c,uint32_t file,const SkeletonBox& s) {
    if(ppc::rd32_ram(c,file+20)!=s.list || ppc::rd32_ram(c,file+s.list+4)!=s.count) return false;
    for(uint32_t i=0;i<s.count;++i) if(ppc::rd32_ram(c,file+s.list+(i+1)*16+20)!=s.entries[i]) return false;
    for(size_t i=0;i<s.bones.size();++i) if(std::memcmp(ppc::hp(c,s.bones[i]+kBoneAt),&s.bytes[i*kBoneBytes],kBoneBytes)!=0) return false;
    return true;
}
#endif
void skeleton_original(Ctx& c) { ppc::op_stwu(c,1,1,-416); uc::call_indirect(c,kSkeletonBoxBody); }
}
void hle_SkeletonBox(Ctx& c) {
#ifndef UC_TRACE_MEM
    const uint32_t out=c.r[4],file=ppc::rd32(c,c.r[3]+232);
    if(ram(out,24)) {
        if(skeleton_check) { static const bool report=std::atexit([] { std::fprintf(stderr,"[skeleton-check] %llu remembered, %llu computed, %llu wrong\n",(unsigned long long)skeleton_hits,(unsigned long long)skeleton_misses,(unsigned long long)skeleton_wrong); })==0; (void)report; }
        const auto found=skeleton_boxes.find(file);
        if(found!=skeleton_boxes.end() && skeleton_same(c,file,found->second)) {
            const uint32_t polls=found->second.polls,before=c.poll_count;
            uint8_t box[24]; std::memcpy(box,found->second.box,24);   // another thread may run at the safe point and change the table
            ++skeleton_hits;
            if(skeleton_check) {
                skeleton_original(c);
                if(std::memcmp(ppc::hp(c,out),box,24)!=0 || c.poll_count-before!=polls) ++skeleton_wrong;
                return;
            }
            // The safe points of the loops that did not run, before the box is written: the original writes it last.
            c.poll_count+=polls;
            for(uint32_t n=(before&0x7FFu)+polls;n>0x7FFu;n-=0x800u) ppc::poll_slow(c);
            gx::note_write_range(out,24);
            std::memcpy(ppc::hp(c,out),box,24);
            c.r[3]=out;
            return;
        }
        SkeletonBox made;
        if(skeleton_read(c,file,made)) {
            const uint32_t before=c.poll_count;
            ++skeleton_misses;
            skeleton_original(c);
            made.polls=c.poll_count-before;
            std::memcpy(made.box,ppc::hp(c,out),24);
            if(skeleton_same(c,file,made)) {
                if(skeleton_boxes.size()>=256) skeleton_boxes.clear();
                skeleton_boxes[file]=std::move(made);
            }
            return;
        }
    }
#endif
    skeleton_original(c);
}

#ifdef UC_VITA_CODE
#include "euler_fused.h"
#include "list_arrays.h"
#include "model_split.h"
#include "physics_split.h"
#include "hit_mesh_split.h"
#include "views_split.h"
#include "axis_matrix.h"
#ifdef UC_AXIS_TEST
#include "../../tools/vita_profile/test_axis_matrix.h"
#endif
void hle_AxisMatrix(ppc::Ctx& c) {
#ifdef UC_AXIS_TEST
    static bool tested = false;
    if (!tested) {
        tested = true;
        axis_test::verify(c);
    }
#endif
#ifndef UC_TRACE_MEM
    static const bool off = std::getenv("UC_AXIS_OFF") != nullptr;
    if (!off && axis_matrix::run(c)) return;
#endif
    ppc::op_stwu(c,1,1,-352);
    uc::call_indirect(c,0x800581AC);
}
#endif

#ifdef UC_VITA_CODE
#include "joint_step.h"
void hle_JointStep(ppc::Ctx& c) {
#ifndef UC_TRACE_MEM
    static const bool off = std::getenv("UC_JOINT_OFF") != nullptr;
    if (!off && joint_step::run(c)) return;
#endif
    ppc::op_stwu(c,1,1,-288);
    uc::call_indirect(c,0x8017FF00);
}
#endif

#ifdef UC_VITA_CODE
#include "joint_basis.h"
void hle_JointBasis(ppc::Ctx& c) {
#ifndef UC_TRACE_MEM
    static const bool off = std::getenv("UC_BASIS_OFF") != nullptr;
    if (!off && joint_basis::run(c)) return;
#endif
    ppc::op_stwu(c,1,1,-864);
    uc::call_indirect(c,0x8018010C);
}
#endif

#ifdef UC_VITA_CODE
#include "joint_weights.h"
void hle_JointWeights(ppc::Ctx& c) {
#ifndef UC_TRACE_MEM
    static const bool off = std::getenv("UC_WEIGHTS_OFF") != nullptr;
    if (!off && joint_weights::run(c)) return;
#endif
    ppc::op_stwu(c,1,1,-96);
    uc::call_indirect(c,0x8017F240);
}
#endif

#ifdef UC_VITA_CODE
#include "sample_curve.h"
#include "animation_sample.h"
void hle_SampleCurve(ppc::Ctx& c) {
#ifndef UC_TRACE_MEM
    static const bool off = std::getenv("UC_CURVE_OFF") != nullptr;
    if (!off && sample_curve::run(c)) return;
#endif
    ppc::op_stwu(c,1,1,-32);
    uc::call_indirect(c,0x80369E6C);
}
void hle_AnimationSample(ppc::Ctx& c) {
#ifndef UC_TRACE_MEM
    static const bool off = std::getenv("UC_SAMPLE_OFF") != nullptr;
    if (!off && animation_sample::run(c)) return;
#endif
    ppc::op_stwu(c,1,1,-608);
    uc::call_indirect(c,0x80163DC8);
}
#endif
