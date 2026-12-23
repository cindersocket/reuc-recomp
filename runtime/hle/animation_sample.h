#pragma once
#include "joint_step.h"
void hle_ModelHistoryIdentity(ppc::Ctx &);
void hle_SampleCurve(ppc::Ctx &);
namespace animation_sample {
using joint_step::get;
using joint_step::put;
using joint_step::ram;
using joint_step::word;
inline bool decode(ppc::Ctx &c, unsigned slot, unsigned out, unsigned index) {
    auto rd = [&](unsigned a) { return word(ppc::hp(c, a)); };
    const unsigned sp = c.r[1], data = rd(slot + 44);
    if (!ram(data, 28) || !ram(sp - 320, 328) || !ram(c.r[2] - 5736, 20))
        return false;
    // Relative dictionary offsets select the track. Keep unknown formats in the guest.
    unsigned dict = data + rd(data + 16), off = 36 + 16 * index;
    if (!rd(data + 16) || !ram(dict, off + 4) || !rd(dict + off))
        return false;
    unsigned record = dict + rd(dict + off);
    if (!ram(record, 32))
        return false;
    unsigned flags = rd(record + 4), type = rd(0x803edf08 + ((flags >> 20) & 28));
    const bool rot = type == 0x8036ae44 || type == 0x8036ad98, move = type == 0x8036ae44 || type == 0x8036ad0c;
    if (!rot && !move && type != 0x8036acf4)
        return false;
    float time = get(ppc::hp(c, slot + 24));
    auto *dst = ppc::hp(c, out);
    unsigned zero = rd(c.r[2] - 5736), one = rd(c.r[2] - 5732);
    gx::note_write_range(out, 76);
    put(dst, flags & 8191);
    for (int j = 4; j <= 12; j += 4)
        put(dst + j, one);
    unsigned frame = sp - (move ? 48 : rot ? 16 : 0);
    auto *p = ppc::hp(c, frame);
    if (frame != sp) {
        gx::note_write_range(frame, sp - frame + 8);
        put(p, sp);
        put(p + sp - frame + 4, c.lr);
    }
    c.r[1] = frame;
    c.r[3] = out + 28;
    c.r[4] = data + 28;
    c.r[5] = record;
    c.r[6] = 0x803edf08;
    c.r[7] = data;
    c.r[8] = flags;
    if (rot) {
        c.r[4] = out + 16;
        c.r[5] = data + 28;
        c.r[6] = record;
        c.r[7] = record + 8;
        c.lr = move ? 0x8036ae94 : 0x8036add4;
        const unsigned format = flags & 0x38000000;
        if (format == 0x08000000 || format == 0) {
            c.r[1] = frame - 144;
            gx::note_write_range(frame - 144, 152);
            put(p - 144, frame);
            put(p + 4, c.lr);
            put(p - 96, 0x43300000);
            put(p - 88, 0x43300000);
            // Preserve the three call sites and the original Euler matrix conversion.
            float angle[3];
            for (unsigned i = 0; i < 3; ++i) {
                unsigned a = rd(record + 8 + i * 4);
                if (format && !(flags & (0x10000u << i))) {
                    c.r[3] = record + a;
                    c.f[1] = time;
                    c.lr = 0x8036a120 + i * 44;
                    hle_SampleCurve(c);
                    angle[i] = float(c.f[1]);
                } else
                    angle[i] = std::bit_cast<float>(a);
            }
            float factor = get(ppc::hp(c, c.r[2] - 5720));
            for (unsigned i = 0; i < 3; ++i)
                c.f[i + 1] = float(angle[i] * factor);
            c.r[3] = out + 28;
            c.lr = 0x8036aa44;
            uc::call_translated(c, 0x803949B8);
            for (unsigned i = 0; i < 3; ++i)
                joint_step::set(dst + 16 + i * 4, angle[i]);
            c.r[1] = frame;
            c.r[3] = record + 20;
        } else
            uc::call_translated(c, 0x8036A028);
        put(dst, word(dst) | 0x80000000);
    } else {
        if (move)
            c.lr = 0x8036ad4c;
        hle_ModelHistoryIdentity(c);
    }
    if (move) {
        c.r[5] = rot ? c.r[3] : record + 8;
        c.r[3] = frame + 8;
        c.r[4] = record;
        c.f[1] = time;
        c.lr = rot ? 0x8036aeb4 : 0x8036ad60;
        uc::call_translated(c, 0x8036AA84);
        for (int i = 0; i < 3; ++i)
            put(dst + 40 + i * 16, word(p + 8 + i * 4));
    } else if (rot)
        for (int i = 0; i < 3; ++i)
            put(dst + 40 + i * 16, zero);
    c.r[1] = sp;
    return true;
}
} // namespace animation_sample

namespace animation_sample {
using joint_step::get;
using joint_step::put;
using joint_step::ram;
using joint_step::word;
inline bool run(ppc::Ctx &c) {
    const unsigned sp = c.r[1], frame = sp - 608, base = c.r[3], out = c.r[4], node = c.r[5], lr = c.lr;
    if (uc::rollback_memory_base || !ram(base, 44) || !ram(out, 76) || !ram(frame - 16, 632) || node >= 65536 ||
        !ram(c.r[2] - 24912, 4) || get(ppc::hp(c, c.r[2] - 24912)) != 0)
        return false;
    auto rd = [&](unsigned a) { return word(ppc::hp(c, a)); };
    unsigned vt = rd(base), n = rd(base + 24), slots = rd(base + 28), weights = rd(base + 32),
             start = rd(base + 36), length = rd(base + 40);
    if (!n || n > 32 || !ram(vt, 80) || rd(vt + 76) != 0x803703f8 || !ram(slots, n * 4) || !ram(weights, n * 4) ||
        (c.poll_count & 2047) + n >= 2048 || start > 0x7fffffff || length > 0x7fffffff - start)
        return false;
    // A single ordinary layer needs no blend. Decide before publishing any writes.
    unsigned selected = 0, index = 0;
    for (unsigned i = 0; i < n; ++i) {
        unsigned slot = rd(slots + 4 * i);
        if (!slot || get(ppc::hp(c, weights + 4 * i)) == 0)
            continue;
        if (!ram(slot, 52))
            return false;
        unsigned mapping = rd(slot + 20);
        if (!ram(mapping, node * 2 + 2))
            return false;
        const auto *p = ppc::hp(c, mapping + node * 2);
        if (p[0] & 0xc0)
            continue;
        if (selected || (i >= start && i < start + length))
            return false;
        selected = slot;
        index = p[0] * 256 + p[1];
    }
    if (selected && (!ram(rd(selected), 60) || rd(rd(selected) + 56) != 0x80370c68 || rd(selected + 48)))
        return false;
    if (!ram(frame - 336, 952))
        return false;
    auto overlaps = [&](unsigned a, unsigned n) { return a < sp + 8 && a + n > frame - 336; };
    if (overlaps(out, 76) || overlaps(base, 44) || overlaps(slots, n * 4) || overlaps(weights, n * 4) ||
        (selected && overlaps(selected, 52)))
        return false;
    auto *p = ppc::hp(c, frame);
    gx::note_write_range(frame - 16, 632);
    put(p, sp);
    put(p + 612, lr);
    c.poll_count += n;
    c.r[0] = (n - 1) * 4;
    c.f[1] = c.ps1[1] = get(ppc::hp(c, weights + 4 * (n - 1)));
    if (selected) {
        put(p - 16, frame);
        put(p + 4, 0x80163f54);
        c.r[1] = frame - 16;
        c.r[3] = selected + 44;
        c.r[4] = out;
        c.r[5] = index;
        c.f[1] = get(ppc::hp(c, selected + 24));
        c.lr = 0x80370cc4;
        if (!decode(c, selected, out, index))
            uc::call_translated(c, 0x8036B0D8);
        c.r[1] = sp;
        c.lr = lr;
    } else {
        gx::note_write_range(out, 4);
        put(ppc::hp(c, out), 0);
        c.r[4] = n - 1;
    }
    c.r[3] = out;
    return true;
}
} // namespace animation_sample
