"""Check the owner, mask and poll boundaries without game files."""

from pathlib import Path
import subprocess
import tempfile

HARNESS = r"""
#include <cassert>
#include <cstdint>
#include <map>
#define UC_GX_STREAM
struct Guest {
    uint32_t r[32]{}, lr{}, poll_count{}, cr[8]{}, xer_so{};
    double f[32]{}, ps1[32]{};
};
struct Local {
    Guest g;
    uint32_t r[32]{}, ctr{};
    std::map<uint32_t, uint32_t> mem;
};
namespace ppcv {
uint32_t rd32(Local& l, uint32_t, uint32_t addr) { return l.mem.at(addr); }
uint32_t rd8(Local& l, uint32_t, uint32_t addr) { return l.mem.at(addr); }
template<int> void wr32(Local& l, uint32_t, uint32_t addr, uint32_t v) { l.mem[addr] = v; }
}
#define Of(i) c.f[i] = 12.0;
#define Op(i) c.ps1[i] = -1.0;
#include "vita_hit_filter.h"

int main() {
    constexpr uint32_t sp=0x80710000, slot=0x804421c4, init=0x80500000, table=0x80900000;
    Local src{};
    src.r[31]=sp;
    src.r[13]=init+27751;
    src.r[26]=sp+112;
    src.r[27]=sp+160;
    src.r[6]=123; src.r[5]=4091;
    src.r[4]=456; src.r[0]=0;
    src.mem={{init,1},{slot+4091*8,123},{slot+4091*8+4,0x1000},
             {slot,456},{slot+4,0x1004},{sp+120,0x10000},
             {sp+160,0x80800008},{0x80800010,table},{table+8,0x8003EE28}};
    auto rejected=[](Local l) {
        hit_filter::Match m{};
        const auto before=l.mem;
        assert(!hit_filter::match(l,m));
        assert(l.mem==before);
    };
    auto t=src; t.r[6]=0; rejected(t);
    t=src; t.r[5]=4092; rejected(t);
    t=src; t.r[0]=4092; rejected(t);
    t=src; t.mem[slot+4]=0x1000; rejected(t);
    t=src; t.mem[slot]++; rejected(t);
    t=src; t.r[6]++; rejected(t);
    t=src; t.mem[init]=0; rejected(t);
    t=src; t.mem[sp+120]=0x20000; rejected(t);
    t=src; t.mem[table+8]++; rejected(t);
    t=src; t.r[26]=sp-4; rejected(t);
    t=src; t.r[27]=sp-16; rejected(t);
    t=src; t.mem[0x80800010]=sp-16; rejected(t);
    struct Getter { uint32_t pc, kind, flags; };
    const Getter getters[]={{0x8003EE28,1,0x00400000},{0x800D8910,8,0xE0000002},
                            {0x80079874,4,0xC8000001},{0x8003EEC8,1,0}};
    for(auto getter : getters) for(int second=0;second<=1;++second)
    for(uint32_t i=0;i<2048;++i) {
        auto l=src;
        if(!second){ l.r[4]=0; l.r[0]=~0u; }
        l.mem[sp+32]=l.r[4];
        l.r[25]=33;
        l.mem[table+8]=getter.pc;
        l.g.xer_so=i&1; l.g.poll_count=0xfffff800u+i;
        if(i>=2032){ rejected(l); continue; }
        hit_filter::Match m{};
        assert(hit_filter::match(l,m));
        hit_filter::apply(l,m);
        assert(l.mem.at(sp+4)==(second?0x8003e66cu:0x8003e648u));
        assert(l.r[25]==(second?0x1004u:33u));
        assert(l.mem.at(sp+40)==getter.kind && l.mem.at(sp+44)==getter.flags);
        assert(l.g.poll_count==0xfffff810u+i && l.g.cr[0]==(4u|(i&1)));
        assert(l.g.f[1]==12 && l.g.ps1[1]==-1);
        hit_filter::verify(l,m);
    }
}
"""


def test_hit_filter():
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / 'hit_filter'
        subprocess.run(['c++', '-std=c++20', '-O2', '-Wall', '-Wextra', '-Werror',
                        '-I', str(Path(__file__).resolve().parent), '-x', 'c++', '-', '-o', exe],
                       input=HARNESS, text=True, check=True)
        subprocess.run([exe], check=True)


if __name__ == '__main__':
    test_hit_filter()
