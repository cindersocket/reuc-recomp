#pragma once
#include "basis_product.h"
#include "gx_write_watch.h"
#include "ppc_rt.h"
#include <bit>
#include <cstring>
void hle_MatrixTranspose4(ppc::Ctx &);
void hle_Leaf_80137BC4(ppc::Ctx &);
// The Vita translation only spills the volatile outputs its callers use.
// The guest stack is observable even after a return, including row helper scratch.
namespace axis_matrix {
inline bool ram(unsigned a, unsigned n) {
    return a - 0x80000000u <= 0x01800000u - n || a - 0x90000000u <= 0x04000000u - n;
}
inline bool run(ppc::Ctx &c) {
    unsigned dst = c.r[3], src = c.r[4], axis = c.r[5], mode = c.r[6], b = c.r[7], sp = c.r[1];
    if (!((axis == 10 && b == 10 && mode <= 1) || ((axis == 12 || axis == 9) && mode == 1 && !b)))
        return false;
    if (((src | dst | sp) & 3) || !ram(src, 64) || !ram(dst, 64) || !ram(sp - 672, 680))
        return false;
    // A buffer may alias the other buffer, but not this call's stack writes.
    const auto touches_stack = [sp](unsigned a) { return a + 64 > sp - 672 && a < sp + 8; };
    if (touches_stack(src) || touches_stack(dst))
        return false;
    uint32_t in[16], out[16];
    std::memcpy(in, ppc::hp(c, src), 64);
    constexpr unsigned sign = __builtin_bswap32(0x80000000u);
    for (auto x : in) {
        unsigned v = __builtin_bswap32(x) & 0x7fffffff;
        if (v >= 0x7f800000 || (v && v < 0x800000))
            return false;
    }
    if (!mode && (in[3] | in[7] | in[11]))
        return false;
    // The three selectors choose (-Z,-Y,-X), (-Z,-X,Y), or (X,-Y,-Z).
    // Work on the stored words so a sign flip also preserves signed zero.
    for (unsigned i = 0; i < 3; ++i) {
        unsigned from = axis == 10 ? 2 - i : axis == 12 ? (i + 2) % 3 : i;
        unsigned flip = (axis == 10 || (axis == 12 && i != 2) || (axis == 9 && i != 0)) ? sign : 0;
        for (unsigned j = 0; j < 4; ++j)
            out[4 * i + j] = in[4 * from + j] ^ flip;
    }
    auto frame = sp - 352;
    auto *p = ppc::hp(c, frame);
    const unsigned lr = c.lr;
    gx::note_write_range(sp - 672, 680);
    gx::note_write_range(dst, 64);
    uc::rollback_note_range(sp - 672, 680);
    uc::rollback_note_range(dst, 64);
    auto word = [&](int offset, unsigned v) {
        auto w = __builtin_bswap32(v);
        std::memcpy(p + offset, &w, 4);
    };
    // The last nested row call leaves its back chain and saved return address.
    word(0, sp);
    word(356, lr);
    word(-128, frame);
    word(4, 0x800581f4);
    if (axis == 10) {
        std::memcpy(p - 104, in, 16);
        std::memcpy(p - 72, in + 4, 16);
        std::memcpy(p - 88, in + 8, 16);
    } else if (axis == 9) {
        std::memcpy(p - 88, in + 8, 16);
        std::memcpy(p - 56, in + 4, 16);
    } else
        std::memcpy(p - 104, in + 8, 16);
    for (unsigned i = 0; i < 3; ++i)
        std::memcpy(p + 104 - i * 16, out + i * 4, 16);
    std::memcpy(out + 12, ppc::hp(c, 0x804b3988), 16);
    std::memcpy(p + 184, out, 64);
    std::memcpy(p + 248, out, 64);
    // The second basis change leaves a transpose and multiply frame in RAM.
    // Keep those native calls, including their signed-zero behavior.
    if (!mode) {
        auto *basis = ppc::hp(c, 0x804b3918);
        for (unsigned i = 0; i < 3; ++i) {
            uint32_t x[4];
            std::memcpy(x, basis + i * 16, 16);
            for (auto &w : x)
                w ^= sign;
            std::memcpy(p + 24 + i * 16, x, 16);
            std::memcpy(p + 152 - i * 16, x, 16);
        }
        std::memcpy(p + 168, out + 12, 16);
        c.r[1] = frame;
        c.r[3] = frame + 120;
        c.lr = 0x8005836c;
        hle_MatrixTranspose4(c);
        c.r[4] = c.r[3];
        c.r[3] = frame + 248;
        c.lr = 0x80058378;
        basis_product::multiply<false>(c);
        c.r[1] = sp;
        c.lr = lr;
    }
    std::memcpy(p + 8, in + 12, 16);
    std::memcpy(p + 296, in + 12, 16);
    std::memcpy(ppc::hp(c, dst), p + 248, 64);
    c.r[3] = frame + 248;
    c.r[4] = __builtin_bswap32(in[14]);
    for (unsigned i = 0; i < 4; ++i)
        c.f[i] = c.ps1[i] = std::bit_cast<float>(__builtin_bswap32(in[15 - i]));
    return true;
}
} // namespace axis_matrix
