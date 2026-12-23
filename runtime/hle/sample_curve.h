#pragma once
#include "joint_step.h"
#include <cmath>
namespace sample_curve {
using joint_step::get;
using joint_step::ram;
using joint_step::word;
inline float ma(float x, float z, float y) {
#ifdef UC_VITA_F32_FMA
    return x * z + y;
#else
    return float(ppc::fused(x, z, y));
#endif
}
inline bool run(ppc::Ctx &c) {
    unsigned sp = c.r[1], src = c.r[3];
    if (uc::rollback_memory_base || !ram(sp - 32, 32) || !ram(src, 16) || !ram(c.r[2] - 5732, 12) ||
        c.gqr[2] != 0x40004 || c.gqr[3] != 0x50005 || c.gqr[6] != 0x05070507 || !std::isfinite(c.f[1]) ||
        float(c.f[1]) != c.f[1])
        return false;
    auto *q = ppc::hp(c, src);
    unsigned n = (unsigned(q[0]) << 8) | q[1];
    if (!n || !ram(src, 16 + 4 * n) || (src < sp && src + 16 + 4 * n > sp - 32))
        return false;
    float t = c.f[1], scale = get(q + 8), bias = get(q + 12);
    auto *keys = q + 16;
    unsigned i = 0, guess = 0, polls = 0;
    int offset = 22;
    unsigned r3 = src, r4 = src + 16 + 4 * (n - 1);
    if (t > keys[0]) {
        if (t >= keys[4 * (n - 1)]) {
            i = n - 1;
            offset = 20;
        } else {
            // The initial index controls the number of backward branches. Walk in the
            // same direction and fall back before any writes if a poll can reschedule.
            float estimate = get(q + 4) * ((t - keys[0]) * float(n));
            if (!(estimate >= 0 && estimate < n))
                return false;
            i = guess = unsigned(estimate);
            r4 = unsigned(t);
            if (r4 < keys[4 * i]) {
                while (i && r4 < keys[4 * i])
                    --i;
                polls = guess - i - 1;
            } else {
                while (i + 1 < n && keys[4 * (i + 1)] <= r4)
                    ++i;
                polls = i - guess;
            }
            if ((c.poll_count & 2047) + polls >= 2048 || i + 1 >= n)
                return false;
            offset = t == keys[i * 4] ? 16 : 14;
        }
    }
    auto *p = ppc::hp(c, sp - 32);
    gx::note_write_range(sp - 32, 32);
    joint_step::put(p, sp);
    auto half = [&](int at, unsigned v) {
        p[at] = v >> 8;
        p[at + 1] = v;
    };
    if (offset <= 16) {
        half(18, n);
        half(28, guess);
        p[24] = r4;
    }
    // Packed keys have an 8-bit time, 12-bit value and signed 12-bit tangent.
    unsigned a = word(keys + 4 * i), v = (a >> 12) & 4095;
    half(offset, v);
    float y = ma(scale, float(v), bias);
    if (offset == 14) {
        unsigned b = word(keys + 4 * i + 4), w = (b >> 12) & 4095;
        int ta = int(a << 20) >> 20, tb = int(b << 20) >> 20;
        half(12, ta);
        half(10, w);
        half(8, tb);
        float z = ma(scale, float(w), bias);
        float dt = t - float(a >> 24), width = float(b >> 24) - float(a >> 24);
        // Match the reciprocal refinement and the rounding of each polynomial term.
        float inv = 1.0f / width;
        inv = -ma(width, inv * inv, -(inv + inv));
        float u = dt * inv;
        auto *k = ppc::hp(c, c.r[2] - 5732);
        float m = ma(dt, inv, -get(k));
        float d = ma(get(k + 4), u, -get(k + 8));
        float tangent = ma(m, ta * (1.0f / 32), u * (tb * (1.0f / 32)));
        y = ma(dt * m, tangent, ma(u, u * (d * (y - z)), y));
        r3 = b;
        r4 = a;
    }
    c.r[3] = r3;
    c.r[4] = r4;
    c.f[1] = c.ps1[1] = y;
    c.poll_count += polls;
    return true;
}
} // namespace sample_curve
