"""The camera and normal matrices of a model at once, in game_094. UC_VITA_CAMERA_ROWS=0 turns it off."""

import argparse
import hashlib
from pathlib import Path

START = 'void fn_803797DC(ppc::Ctx& c) {'
END = '  /*80379AFC*/ { return; }'
HOOK = '  /*80379898*/ { goto L_803799F4; }'
BODY = r"""
#include <cstdlib>
#include <cstring>

namespace {
bool camera_rows(ppc::Ctx& c, const uint32_t* r) {
    static const bool enabled = [] {
        const char* p = std::getenv("UC_VITA_CAMERA_ROWS");
        return !p || (p[0]=='1' && !p[1]);
    }();
    const unsigned n=r[19], src=r[15], dst=r[16], flags=r[18];
    if (!enabled || n<4 || n>256 || r[22] || c.gqr[0] ||
        (c.poll_count & 2047) + 2*n >= 2048) return false;
    const auto ram=[](unsigned a,unsigned len) {
        return a-0x80000000u<=0x01800000u-len || a-0x90000000u<=0x04000000u-len;
    };
    if (!ram(src,48*n) || !ram(dst,36*n) || !ram(flags,4*n) || !ram(r[21],4) ||
        (src<dst+36*n && dst<src+48*n) || (flags<dst+36*n && dst<flags+4*n))
        return false;

    // The first walk resolves optional per-joint camera overrides.
    // Prove it has no effects before writing anything to the normal buffer.
    const unsigned model=ppc::rd32(c,r[21]);
    if (!ram(model,104)) return false;
    const unsigned ids=model+64+ppc::rd32(c,model+100)+4;
    const unsigned table=ppc::rd32(c,model+20);
    if (!ram(ids,4*n)) return false;
    for (unsigned i=0;i<n;i++) {
        if ((ppc::rd32(c,flags+4*i)&0x200000ffu)!=0x20000000u) return false;
        const unsigned id=ppc::rd32(c,ids+4*i);
        if (id>=0x80000000u || !table) continue;
        const unsigned slot=model+table+16*(id+1)+20;
        if (!ram(slot,4)) return false;
        const unsigned offset=ppc::rd32(c,slot);
        if (!offset) continue;
        const unsigned node=model+table+offset;
        if (!ram(node,24) || (ppc::rd32(c,node+20)&0x400u)) return false;
    }

    // Copy the upper 3x3 verbatim in guest byte order. The last translated
    // copy preserves the outgoing floating register and call state.
    c.poll_count += 2*n;
    auto* out=ppc::hp(c,dst);
    const auto* in=ppc::hp(c,src);
    for (unsigned i=0;i<n-1;i++,out+=36,in+=48) {
        ppcv::note(dst+36*i,35);
        std::memcpy(out,in,12);
        std::memcpy(out+12,in+16,12);
        std::memcpy(out+24,in+32,12);
    }
    c.r[3]=dst+36*(n-1);
    c.r[4]=src+48*(n-1);
    c.lr=0x80379A58u;
    il_803947A4(c);
    return true;
}
}
"""


def verify(s):
    s=s.replace('  UC_ENTER(0x803797DCu);','''  UC_ENTER(0x803797DCu);
#ifdef __vita__
#error "Camera verification uses a Mac-only stack buffer"
#endif
  unsigned char row_expected[256*36];
  unsigned row_poll=0,row_lr=0,row_r3=0,row_r4=0;
  double row_f1=0;
  bool row_verify=false;''')
    s=s.replace('  if (camera_rows(c,l.r)) goto L_80379AAC;', '''  {
    auto old3=c.r[3], old4=c.r[4], oldlr=c.lr, oldp=c.poll_count;
    double oldf=c.f[1];
    if (camera_rows(c,l.r)) {
        row_verify=true;
        row_r3=c.r[3]; row_r4=c.r[4]; row_f1=c.f[1]; row_lr=c.lr; row_poll=c.poll_count;
        auto ptr=ppc::hp(c,l.r[16]);
        memcpy(row_expected,ptr,36*l.r[19]);
        memset(ptr,0xa5,36*l.r[19]);
        c.r[3]=old3;c.r[4]=old4;c.f[1]=oldf;c.lr=oldlr;c.poll_count=oldp;
    }
  }''')
    s=s.replace('L_80379AAC:;', '''L_80379AAC:;
  if(row_verify && (row_poll!=c.poll_count || row_lr!=c.lr || row_r3!=c.r[3] || row_r4!=c.r[4] ||
     memcmp(&row_f1,&c.f[1],8) || memcmp(row_expected,ppc::hp(c,l.r[16]),36*l.r[19]))) {
      fprintf(stderr,"[mismatch] n=%u poll %u/%u lr %x/%x r3 %x/%x r4 %x/%x\\n",l.r[19],row_poll,c.poll_count,row_lr,c.lr,row_r3,c.r[3],row_r4,c.r[4]);
      std::exit(2);
  }''')
    return "#include <cstdio>\n"+s


def generate(source):
    first = source.index(START)
    last = source.index(END, first) + len(END)
    digest = hashlib.sha256(source[first:last].encode()).hexdigest()
    if digest != 'a823c39023ad3b3e4db8a79ff754b80f2b143a631675a524fe614f10b9df3dc4' or source.count(HOOK) != 1:
        raise ValueError("review camera translation before using the shortcut")
    return source.replace(START, BODY + START).replace(
        HOOK, '  if (camera_rows(c,l.r)) goto L_80379AAC;\n' + HOOK)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--verify', action='store_true', help='Mac only, replay both loops and compare each accepted batch')
    args = parser.parse_args()
    result = generate(args.source.read_text())
    if args.verify:
        result = verify(result)
    with args.output.open('x') as out:
        out.write(result)
