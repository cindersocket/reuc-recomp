#pragma once
#include "joint_step.h"

namespace joint_weights {
using joint_step::get;
using joint_step::put;
using joint_step::ram;
using joint_step::set;
using joint_step::word;

inline bool run(ppc::Ctx &c) {
    const unsigned sp = c.r[1], frame = sp - 96, base = c.r[3], links = c.r[4], dst = base + 424;
    if (uc::rollback_memory_base || (base & 3) || !ram(base, 472) || !ram(frame - 16, 120))
        return false;
    const unsigned cfg = word(ppc::hp(c, base));
    if (!ram(cfg, 100))
        return false;
    const unsigned pairs = word(ppc::hp(c, cfg + 92));
    if (pairs == 0 || pairs > 8 || !ram(links, pairs * 8))
        return false;
    auto conflict = [&](unsigned a, unsigned n) {
        return (a < sp + 8 && a + n > frame - 16) || (a < dst + 48 && a + n > dst);
    };
    if (conflict(cfg, 100) || conflict(links, 8 * pairs) || conflict(base, 4) ||
        (dst < sp + 8 && dst + 48 > frame - 16))
        return false;

    // The aligned 48-byte clear polls three times. Each pair polls twice,
    // and each populated link takes two more backward branches.
    const unsigned char *rows[16];
    unsigned polls = 3 + 2 * pairs;
    for (unsigned i = 0; i < 2 * pairs; ++i) {
        const unsigned src = word(ppc::hp(c, links + 4 * i));
        if (!src) {
            rows[i] = nullptr;
            continue;
        }
        if (!ram(src, 424) || conflict(src + 328, 96))
            return false;
        rows[i] = ppc::hp(c, src + 328);
        polls += 2;
    }
    if (polls == 3 + 2 * pairs || (c.poll_count & 2047) + polls >= 2048)
        return false;

    float sum[12] = {}, last[4], weighted[4], previous = 0;
    const float decay = get(ppc::hp(c, cfg + 96));
    float weight = decay;
    for (unsigned i = 0; i < 2 * pairs; ++i) {
        if (const auto *src = rows[i]) {
            previous = sum[11];
            for (unsigned j = 0; j < 12; ++j) {
                const float v = get(src + 4 * j) + get(src + 48 + 4 * j);
                const float term = v * weight;
                if (j >= 8) {
                    last[j - 8] = v;
                    weighted[j - 8] = term;
                }
                sum[j] += term;
            }
        }
        // An empty link still advances the power.
        weight *= decay;
    }
    auto *p = ppc::hp(c, frame), *out = ppc::hp(c, dst);
    gx::note_write_range(frame - 16, 120);
    gx::note_write_range(dst, 48);
    put(p - 16, frame);
    put(p, sp);
    put(p + 4, 0x8017f270);
    put(p + 100, c.lr);
    for (unsigned i = 0; i < 4; ++i) {
        set(p + 8 + 4 * i, last[i]);
        set(p + 24 + 4 * i, weighted[i]);
    }
    for (unsigned i = 0; i < 12; ++i)
        set(out + 4 * i, sum[i]);
    c.poll_count += polls;
    c.r[3] = cfg;
    c.r[4] = frame + 24;
    c.f[1] = c.ps1[1] = previous;
    return true;
}
} // namespace joint_weights
