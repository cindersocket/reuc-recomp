#pragma once
#include "basis_product.h"
#include "joint_step.h"
void hle_Leaf_80137BC4(ppc::Ctx &);
void hle_Leaf_80138AF8(ppc::Ctx &);
namespace joint_basis {
using joint_step::get;
using joint_step::put;
using joint_step::ram;
using joint_step::set;
using joint_step::word;
inline bool run(ppc::Ctx &c) {
    // The stream build omits GX write marks. Keep rollback on the original stores.
    if (uc::rollback_memory_base)
        return false;
    const unsigned sp = c.r[1], frame = sp - 864, base = c.r[3], model = c.r[4], target = c.r[5], ref = c.r[6],
                   lr = c.lr;
    if (c.f[1] != 1 || !ram(frame - 1072, 1944) || !ram(base, 40) || !ram(model, 4) || !ram(target, 64) ||
        !ram(ref, 64) || !ram(c.r[2] - 24256, 8) || get(ppc::hp(c, c.r[2] - 24256)) != 1)
        return false;
    auto *b = ppc::hp(c, base);
    const unsigned cfg = word(b), vt = word(ppc::hp(c, model));
    if (!ram(cfg, 16) || !ram(vt, 84) || word(ppc::hp(c, cfg + 4)) != 10 ||
        word(ppc::hp(c, vt + 52)) != 0x8002f930 || word(ppc::hp(c, vt + 80)) != 0x8003091c)
        return false;
    // Both virtual targets and the axis must be known before writing any scratch.
    auto overlap = [&](unsigned addr, unsigned size) { return addr < sp + 8 && addr + size > frame - 1072; };
    if (overlap(base, 40) || overlap(model, 4) || overlap(cfg, 16) || overlap(vt, 84) || overlap(target, 64) ||
        overlap(ref, 64))
        return false;
    const unsigned k20 = c.r[20], k21 = c.r[21], k22 = c.r[22];
    auto *p = ppc::hp(c, frame);
    auto copy = [p](int d, int s, unsigned n = 16) { std::memcpy(p + d, p + s, n); };
    auto call = [&](unsigned pc, unsigned ret, unsigned dest, unsigned src, unsigned arg) {
        c.r[3] = frame + dest;
        c.r[4] = src;
        c.r[5] = arg;
        c.lr = ret;
        uc::call_translated(c, pc);
    };
    gx::note_write_range(frame, 872);
    c.r[1] = frame;
    put(p, sp);
    put(p + 868, lr);
    std::memcpy(p + 456, b + 24, 16);
    c.r[6] = 0;
    call(0x8002F930, 0x80180248, 600, model, word(b + 8));
    c.r[6] = 0;
    c.r[7] = 10;
    call(0x800581A8, 0x80180260, 728, frame + 600, 10);
    // Axis 10 maps translation to (-Z, -Y, -X, W). Preserve both helper frames.
    auto translate = [&](int src, int dst, unsigned ret) {
        put(p - 32, frame);
        put(p + 4, ret);
        copy(-24, src);
        for (int i = 0; i < 3; ++i)
            put(p + dst + i * 4, word(p + src + 8 - i * 4) ^ 0x80000000);
        put(p + dst + 12, word(p + src + 12));
    };
    gx::note_write_range(frame - 32, 32);
    translate(776, 72, 0x80180270);
    copy(776, 72);
    call(0x800594AC, 0x8018028C, 440, frame + 456, ref);
    copy(424, 440);
    std::memcpy(p + 344, ppc::hp(c, target + 48), 16);
    copy(328, 344);
    set(p + 424, get(p + 424) - get(p + 344));
    set(p + 428, get(p + 428) - get(p + 332));
    put(p + 436, word(ppc::hp(c, c.r[2] - 24252)));
    c.r[3] = frame + 424;
    c.lr = 0x801802E0;
    uc::call_translated(c, 0x80139A7C);
    if (word(ppc::hp(c, cfg + 12)) == 2) {
        call(0x80139580, 0x80180304, 296, frame + 424, 0x804b3918);
        call(0x80139B6C, 0x80180310, 312, frame + 296, c.r[5]);
        copy(392, 312);
        call(0x80139580, 0x8018032C, 280, frame + 392, frame + 424);
        copy(408, 280);
    } else {
        call(0x80139580, 0x80180350, 248, 0x804b3928, frame + 424);
        call(0x80139B6C, 0x8018035C, 264, frame + 248, c.r[5]);
        copy(408, 264);
        call(0x80139580, 0x80180378, 232, frame + 424, frame + 408);
        copy(392, 232);
    }
    copy(664, 408);
    copy(680, 392);
    copy(696, 424);
    std::memcpy(p + 712, ppc::hp(c, 0x804b3988), 16);
    c.r[3] = frame + 664;
    c.r[4] = frame + 728;
    c.lr = 0x80180414;
    hle_Leaf_80137BC4(c);
    copy(216, 776);
    copy(712, 216);
    const unsigned id = word(b + 8);
    // Materialize the reversed, negated rows and the original temporary vectors.
    // Keep both matrix products to preserve accumulation order and signed zero.
    gx::note_write_range(frame - 1072, 1072);
    put(p - 1072, frame);
    put(p + 4, 0x8018044c);
    for (int i = 0; i < 3; ++i) {
        int row = 664 + i * 16, temp = -1072 + 248 + i * 32;
        copy(temp, row);
        for (int j = 0; j < 16; j += 4) {
            put(p + temp + 16 + j, word(p + row + j) ^ 0x80000000);
            put(p + 8 + i * 16 + j, word(ppc::hp(c, 0x804b3938 - 16 * i + j)) ^ 0x80000000);
        }
        copy(-104 + 16 * (2 - i), temp + 16);
    }
    copy(-1064, 712);
    copy(-56, 712);
    copy(472, -104, 64);
    copy(536, 8, 48);
    std::memcpy(p + 584, ppc::hp(c, 0x804b3988), 16);
    c.r[3] = frame + 472;
    c.r[4] = frame + 536;
    c.lr = 0x801804fc;
    basis_product::multiply<true>(c);
    translate(712, 56, 0x8018050c);
    c.r[3] = frame + 472;
    c.r[4] = frame + 56;
    hle_Leaf_80138AF8(c);
    c.r[3] = model;
    c.r[4] = id;
    c.r[5] = frame + 472;
    c.lr = 0x80180534;
    uc::call_translated(c, 0x8003091C);
    c.r[1] = sp;
    c.lr = lr;
    c.r[20] = k20;
    c.r[21] = k21;
    c.r[22] = k22;
    return true;
}
} // namespace joint_basis
