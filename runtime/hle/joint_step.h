#pragma once
#include "dispatch.h"
#include "gx_write_watch.h"
#include <bit>
#include <cmath>
#include <cstring>
void hle_Leaf_8013939C(ppc::Ctx &);
void hle_Leaf_8013969C(ppc::Ctx &);

namespace joint_step {
inline unsigned word(const unsigned char *p) {
    unsigned v;
    std::memcpy(&v, p, 4);
    return __builtin_bswap32(v);
}
inline float get(const unsigned char *p) { return std::bit_cast<float>(word(p)); }
inline void put(unsigned char *p, unsigned v) {
    v = __builtin_bswap32(v);
    std::memcpy(p, &v, 4);
}
inline void set(unsigned char *p, float v) { put(p, std::bit_cast<unsigned>(v)); }
inline bool ram(unsigned a, unsigned n) {
    return a - 0x80000000u <= 0x01800000u - n || a - 0x90000000u <= 0x04000000u - n;
}
inline bool run(ppc::Ctx &c) {
    // The stream build omits GX write marks. Keep rollback on the original stores.
    if (uc::rollback_memory_base)
        return false;
    const unsigned sp = c.r[1], frame = sp - 288, base = c.r[3], index = c.r[4], model = c.r[5], limit = c.r[6],
                   id = c.r[7], lr = c.lr;
    const double dt = c.f[1];
    if (index > 4 || !ram(base, 145) || !ram(frame, 296) || !ram(model, 64) || !ram(c.r[2] - 26224, 1984) ||
        (base < sp + 8 && base + 145 > frame) || (model < sp + 8 && model + 64 > frame))
        return false;
    auto *b = ppc::hp(c, base), *p = ppc::hp(c, frame), *v = b + 40 + index * 16;
    if (!ram(word(b), 20))
        return false;
    auto *origin = ppc::hp(c, model + 48);
    const float epsilon = get(ppc::hp(c, c.r[2] - 24244));
    gx::note_write_range(frame, 296);
    put(p, sp);
    put(p + 292, lr);
    c.r[1] = frame;
    std::memcpy(p + 200, b + 24, 16);
    // The first three lanes decide whether all four advance.
    bool changed = false;
    for (unsigned i = 0; i < 12; i += 4) {
        c.f[1] = c.ps1[1] = get(v + i);
        c.f[2] = c.ps1[2] = epsilon;
        if (!(std::fabs(c.f[1]) <= epsilon)) {
            changed = true;
            for (unsigned j = 0; j < 16; j += 4) {
                float delta = ppc::rnd_s(get(v + j) * dt);
                set(p + 168 + j, delta);
                set(p + 200 + j, get(b + 24 + j) + delta);
            }
            c.f[1] = c.ps1[1] = get(b + 36);
            break;
        }
    }
    // Let the guest run its ordered constraints and polls before reading the origin.
    if (word(ppc::hp(c, word(b) + 16)) == 1 && limit) {
        c.r[3] = limit;
        c.r[4] = frame + 184;
        c.r[5] = base + 24;
        c.r[6] = frame + 200;
        c.r[7] = id;
        c.lr = 0x8017ffe8;
        uc::call_translated(c, 0x801BE998);
        if (c.r[3] == 1) {
            changed = true;
            std::memcpy(p + 200, p + 184, 16);
            gx::note_write_range(base + 144, 1);
            b[144] = 1;
        }
    }
    c.r[3] = base + 40 + index * 16;
    if (!changed) {
        c.r[4] = 0x804b3908;
        hle_Leaf_8013939C(c);
    } else {
        // Keep normalization and reciprocal rounding identical, including stack spills.
        std::memcpy(p + 88, origin, 16);
        for (unsigned j = 0; j < 16; j += 4)
            set(p + 72 + j, get(p + 200 + j) - get(origin + j));
        std::memcpy(p + 56, p + 72, 16);
        c.r[3] = frame + 40;
        c.r[4] = frame + 56;
        c.lr = 0x80180058;
        uc::call_translated(c, 0x80139B6C);
        std::memcpy(p + 8, origin, 16);
        const float length = get(b + 120);
        for (unsigned j = 0; j < 16; j += 4) {
            float offset = get(p + 40 + j) * length;
            set(p + 24 + j, offset);
            float pos = get(origin + j) + offset;
            set(p + 152 + j, pos);
            set(p + 200 + j, pos);
            set(p + 104 + j, pos - get(b + 24 + j));
        }
        std::memcpy(p + 120, p + 104, 16);
        c.r[3] = frame + 136;
        c.r[4] = frame + 120;
        c.f[1] = dt;
        c.lr = 0x801800c8;
        hle_Leaf_8013969C(c);
        gx::note_write_range(base + 40 + index * 16, 16);
        std::memcpy(v, p + 136, 16);
        c.r[3] = base + 24;
        c.r[4] = frame + 200;
        hle_Leaf_8013939C(c);
    }
    c.r[1] = sp;
    c.lr = lr;
    return true;
}
} // namespace joint_step
