"""Overlay the Vita stream script parser. UC_VITA_SCRIPT_CHAR=0 off, 1 (default) the character leaf, 2 checks it."""
import argparse
import hashlib
from pathlib import Path

import vita_script_scan

HEADER = r"""
#if !defined(UC_GX_STREAM) || defined(UC_TRACE) || defined(UC_TRACE_MEM)
#error Script character lookup requires untraced stream math
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <type_traits>
namespace script_character {
constexpr unsigned address=0x803d8d50u;
struct Alphabet {
    uint8_t bytes[12]{}, first[256]{};
    bool valid=false;
    unsigned position(const uint8_t* p,uint8_t ch) {
        if (!valid || std::memcmp(bytes,p,12)) {
            std::memcpy(bytes,p,12);
            std::memset(first,12,sizeof first);
            for(int i=11;i>=0;--i) first[bytes[i]]=uint8_t(i);
            valid=true;
        }
        return first[ch];
    }
};

static bool eligible(ppc::Ctx& c) {
    const unsigned sp=c.r[1], base=sp-48;
    if (uc::rollback_memory_base || (sp&3) ||
        (base-0x80000000u>0x01800000u-48 && base-0x90000000u>0x04000000u-48) ||
        (base<address+12 && sp>address)) return false;
    return true;
}
static thread_local Alphabet alphabet;
static bool run(ppc::Ctx& c) {
    if (!eligible(c)) return false;
    const unsigned sp=c.r[1], base=sp-48;
    const auto* p=ppc::hp(c,address);
    const unsigned i=alphabet.position(p,uint8_t(c.r[4]));
    // The translated leaf polls only after an unsuccessful first group.
    if(i>=6 && (c.poll_count&2047u)==2047) return false;
    ppc::wr32_ram(c,base,sp);
    std::memcpy(ppc::hp(c,base+8),p,12);
    for(unsigned r=26;r<=31;++r) ppc::wr32_ram(c,base+24+4*(r-26),c.r[r]);
    ppc::op_extsb(c,4,3,false);
    for(unsigned r=4;r<=12;++r) c.r[r]=p[15-r];
    c.r[0]=uint32_t(int32_t(int8_t(p[i<12?i:11])));
    ppc::op_cmp(c,0,3,0);
    c.r[3]=i<12;
    c.ctr=i<6?2:i<12?1:0;
    c.poll_count+=i>=6;
    return true;
}

static __attribute__((noinline)) void check(ppc::Ctx& c) {
    static_assert(std::is_trivially_copyable_v<ppc::Ctx>);
    struct Images { unsigned char before[sizeof c], after[sizeof c], old[48], out[48]; };
    static thread_local Images m;
    if(!eligible(c)) { hle_Leaf_80078A00(c); return; }
    auto* stack=ppc::hp(c,c.r[1]-48);
    std::memcpy(m.before,&c,sizeof c);
    std::memcpy(m.old,stack,48);
    if (!run(c)) { hle_Leaf_80078A00(c); return; }
    std::memcpy(m.after,&c,sizeof c);
    std::memcpy(m.out,stack,48);
    std::memcpy(&c,m.before,sizeof c);
    std::memcpy(stack,m.old,48);
    hle_Leaf_80078A00(c);
    if(std::memcmp(m.after,&c,sizeof c) || std::memcmp(m.out,stack,48)) {
        std::fprintf(stderr,"[character] mismatch at %08x\n",c.lr);
        std::fflush(stderr);
        std::abort();
    }
    static thread_local unsigned total;
    if(!(total++%100000)) std::fprintf(stderr,"[character] checked %u\n",total);
}
static int setting() {
    static const int mode=[]{
        if(std::getenv("UC_LEAF_OFF") || std::getenv("UC_LEAF_VERIFY")) return 0;
        const auto* s=std::getenv("UC_VITA_SCRIPT_CHAR");
        return s ? ((*s=='1'||*s=='2') && !s[1] ? *s-'0' : 0) : 1;
    }();
    return mode;
}
// Only the final character needs to leave a stack image. Stop before any
// poll that could expose a partial iteration to another guest thread.
static unsigned skip(ppc::Ctx& c,unsigned pos) {
    if(!eligible(c)) return pos;
    const unsigned base=c.r[1]-48;
    const auto* p=ppc::hp(c,address);
    unsigned room=2047-(c.poll_count&2047);
    while(room && (pos-0x80000000u<0x01800000u || pos-0x90000000u<0x04000000u)) {
        if(pos-base+1u<=48) break; // also guard the next byte the parser reads
        const auto ch=ppc::rd8_ram(c,pos);
        if(!ch || ch==36 || ch==39 || ch==34) break;
        const unsigned i=alphabet.position(p,ch);
        const unsigned cost=1+(i>=6);
        if(i>=12 || cost>room) break;
        room-=cost;
        c.poll_count+=cost;
        ++pos;
    }
    return pos;
}
static void lookup(ppc::Ctx& c) {
    const int mode=setting();
    if(mode==2) check(c);
    else if(!mode || !run(c)) hle_Leaf_80078A00(c);
}
}
"""


def generate(source):
    root = Path(__file__).resolve().parents[1]
    leaf = (root / "runtime/hle/leaf_gen.cpp").read_text()
    start = leaf.index("static void fast_Leaf_80078A00(")
    body = leaf[start:leaf.index("\n}", start)+2]
    if hashlib.sha256(body.encode()).hexdigest() != "1081367852942fa2d8000f78a743322b49f985bfcb8b35aa1351ef91ec5797f9":
        raise ValueError("review character leaf")
    text = vita_script_scan.generate(source)
    start = text.index("void fn_80077F98(")
    end = text.index("\n}", start)+3
    parser = text[start:end]
    if hashlib.sha256(parser.encode()).hexdigest() != "c0be7e398ce6d2baaf93bb586d65ab62af1c2c06ecf426444151411ca7e8c92c":
        raise ValueError("review parser and poll sites")
    parser = parser.replace("L_80078078:;", """L_80078078:;
  if (script_character::setting()==1) l.r[31]=script_character::skip(c,l.r[31]);""")
    parser = parser.replace("invoke_hle<hle_Leaf_80078A00>", "invoke_hle<script_character::lookup>")
    return text[:start]+HEADER+parser+text[end:]


def instrument(text):
    """Use the same Mac capture boundary as vita_matrix_counts.py."""
    probe = r"""
#include <atomic>
#include <cstdio>
extern std::atomic<unsigned> capture;
namespace {
struct CharacterCounts {
    std::atomic<unsigned> calls{},native{},skipped{};
    ~CharacterCounts(){
        std::fprintf(stderr,"CHARS %u %u %u\n",calls.load(),native.load(),skipped.load());
    }
};
CharacterCounts character_counts;
bool counting_characters(){
    const auto t=capture.load();
    return t>=3720 && t<4080;
}
}
"""
    for marker, field in (("room-=cost;", "skipped"), ("if(mode==2) check(c);", "calls"),
                          ("c.poll_count+=i>=6;", "native")):
        if text.count(marker) != 1:
            raise ValueError("check character counter site")
        text = text.replace(marker, f"if(counting_characters()) ++character_counts.{field};\n    " + marker)
    return probe + text


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("source", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--counts", action="store_true", help="use the Mac capture counter")
    args = cli.parse_args()
    result = generate(args.source)
    if args.counts:
        result = instrument(result)
    with args.output.open("x") as dest:
        dest.write(result)
