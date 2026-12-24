// Included by sdk_math.cpp (it uses the vector helpers there). Functions of the game's collision search, for the Vita translation, where a function
// keeps r14-r31 and f14-f31 to itself: what is left in memory, the poll counter and the registers a caller can see are those of the translated body.
#pragma once
#include <algorithm>
#include <bit>
#include "tree_batch.h"
#ifdef UC_VITA_SLOT_LIMIT
#include "collision_extent.h"
#endif
namespace collision {
inline bool overlap(uint32_t a, uint32_t n, uint32_t b, uint32_t m) { return a < b + m && b < a + n; }

// The caller always runs the last candidate normally. That call overwrites the
// saved registers and all unconditional temporaries, even on an immediate miss.
// Only tvec and qvec can survive from two different earlier triangles.
struct MissScratch {
    V3 t{}, q{};
    bool wrote_t = false, wrote_q = false;

    void write(uint8_t* out) const {
        if (wrote_t) { put_pair(out + 12, wide(t.xy)); put_f32(out + 20, t.z); }
        if (wrote_q) { put_pair(out, wide(q.xy)); put_f32(out + 8, q.z); }
    }
};

template<class Address>
SDK_INLINE uint32_t reject_run(Ctx& c, uint32_t p0, uint32_t p1, uint32_t first,
                               uint32_t last, MissScratch& scratch, Address address) {
    const auto start = vld(c, p0), dir = vsub(vld(c, p1), start);
    const auto eps = f32_at(c, c.r[2] - 32296), zero = f32_at(c, c.r[2] - 32304);
    uint32_t i = first;
    for (; i < last; ++i) {
        const auto at = address(i);
        if (!at) break;
        const auto a = vld(c, at);
        const auto e1 = vsub(vld(c, at + 12), a), e2 = vsub(vld(c, at + 24), a);
        const auto p = vcross(dir, e2);
        const auto det = vdot(e1, p);
        if (det < eps) continue;
        const auto tv = vsub(start, a);
        const auto u = vdot(tv, p);
        if (!(u < zero || u > det)) {
            const auto qv = vcross(tv, e1);
            const auto v = vdot(dir, qv);
            // Leave the division, endpoint check and any hit to the ordinary call.
            if (!(v < zero || rs(u + v) > det)) break;
            scratch.q = qv;
            scratch.wrote_q = true;
        }
        scratch.t = tv;
        scratch.wrote_t = true;
    }
    return i;
}

// 8004565C: tests the segment r6 -> r7 against the loose triangles of the scene, a table of 1024 slots of 60 bytes at r3 + 336 (used, mask, owner at
// +8, three vertices at +12), and adds each hit to the buffer r4. Most slots are empty, so nearly all of the time went into walking the table.
inline bool slot_scan(Ctx& c) {
    const uint32_t sp = c.r[1], frame = sp - 96, base = c.r[3], buffer = c.r[4], mask = c.r[5], p0 = c.r[6], p1 = c.r[7], lr = c.lr;
    constexpr uint32_t kSlots = 1024, kSize = 60;
    if (uc::rollback_memory_base || !in_ram(base, 336 + kSlots * kSize) || !in_ram(frame - 144, 248) || !in_ram(p0, 12) || !in_ram(p1, 12)) return false;
    uint32_t keep[12];
    std::memcpy(keep, c.r + 20, sizeof(keep));
    put32(ppc::hp(c, frame), sp); put32(ppc::hp(c, sp + 4), lr);
    c.r[1] = frame;
    const uint8_t* const table = ppc::hp(c, base + 336);
    uint32_t hit = 0, polls = c.poll_count;
#ifdef UC_VITA_SLOT_LIMIT
    uint32_t limit = overlap(base, 336 + kSlots * kSize, buffer, 3700) ||
        overlap(base, 336 + kSlots * kSize, frame - 144, 248) ? kSlots : collision_extent::begin(base, table);
#endif
    for (uint32_t i = 0; i < kSlots; ++i) {
#ifdef UC_VITA_SLOT_LIMIT
        if (i >= limit && !collision_extent::resume(table, i, limit, polls, [&](uint32_t at) {
            c.poll_count = at;
            ppc::poll_slow(c);
            return c.poll_count;
        })) break;
#endif
        const uint8_t* const slot = table + i * kSize;
        __builtin_prefetch(slot + 8 * kSize);
        if (slot[0] != 0 && slot[1] == mask) [[unlikely]] {
            const uint32_t at = i * kSize;
            c.poll_count = polls;
            c.r[20] = buffer; c.r[21] = mask; c.r[22] = p0; c.r[23] = p1; c.r[24] = i; c.r[25] = hit; c.r[31] = 0;
            c.r[26] = base + 348 + at; c.r[27] = base + 360 + at; c.r[28] = base + 372 + at; c.r[29] = base + 384 + at; c.r[30] = base + at;
            c.r[3] = frame + 28; c.r[4] = p0; c.r[5] = p1; c.r[6] = c.r[27]; c.r[7] = c.r[28]; c.r[8] = c.r[29];
            c.lr = 0x800456D0u;
            if (segment_triangle_hit(c)) {
                c.r[4] = p0; c.r[3] = frame + 28; c.r[5] = frame + 16; c.lr = 0x800456E8u;
                hle_PSVECSubtract(c);
                c.r[3] = frame + 16; c.lr = 0x800456F0u;
                hle_PSVECMag(c);
                put32(ppc::hp(c, frame + 8), 0);
                c.r[3] = buffer; c.r[4] = frame + 28; c.r[5] = c.r[26]; c.r[6] = 0; c.r[7] = c.r[27]; c.r[8] = c.r[28]; c.r[9] = c.r[29];
                c.r[10] = ppc::rd32_ram(c, c.r[30] + 344); c.lr = 0x80045718u;
                uc::call_translated(c, 0x80046704u);
                hit = 1;
            }
            polls = c.poll_count;
        }
        if (i + 1 < kSlots && (++polls & 0x7FFu) == 0) [[unlikely]] {   // ppc::poll with the counter in a register
            c.poll_count = polls;
            ppc::poll_slow(c);
            polls = c.poll_count;
        }
    }
    c.poll_count = polls;
    std::memcpy(c.r + 20, keep, sizeof(keep));
    c.r[3] = hit; c.r[1] = sp; c.lr = lr;
    return true;
}

// The tree's box and sphere tests share the translated distance calculation.
// Keep the order and precision of every region test identical to 801371B4.
template<class Temp, class Done>
SDK_INLINE bool nearest(Ctx& c, uint32_t frame, uint32_t a, uint32_t b, float zero,
                        V3 p, V3 va, V3 vb, V3 vc, Temp temp, Done done) {
    auto scale = [](const V3& v, float s) { return V3{v.xy * FloatPair{s,s}, v.z * s}; };
    auto sum = [](const V3& x, const V3& y) { return V3{x.xy + y.xy, x.z + y.z}; };
    const V3 ab = vsub(vb, va), ac = vsub(vc, va), ap = vsub(p, va);
    temp(80, ab); temp(68, ac); temp(56, ap);
    const float d1 = float(vdot(ab, ap)), d2 = float(vdot(ac, ap));
    if (d1 <= zero && d2 <= zero) return done(0, va, frame + 68, frame + 56, va.xy[1]);
    const V3 bp = vsub(p, vb);
    temp(44, bp);
    const float d3 = float(vdot(ab, bp)), d4 = float(vdot(ac, bp));
    if (d3 >= zero && d4 <= d3) return done(1, vb, frame + 68, frame + 44, vb.xy[1]);
    const float wc = float(ppc::fused(d1, d4, -double(d3 * d2)));
    if (wc <= zero && d1 >= zero && d3 <= zero) {
        const float t = d1 / (d1 - d3);
        const V3 at = sum(scale(ab, t), va);
        temp(20, at);
        return done(3, at, frame + 20, a, t);
    }
    const V3 cp = vsub(p, vc);
    temp(32, cp);
    const float d5 = float(vdot(ab, cp)), d6 = float(vdot(ac, cp));
    if (d6 >= zero && d5 <= d6) return done(2, vc, frame + 68, frame + 32, vc.xy[1]);
    const float wb = float(ppc::fused(d5, d2, -double(d1 * d6)));
    if (wb <= zero && d2 >= zero && d6 <= zero) {
        const float t = d2 / (d2 - d6);
        const V3 at = sum(scale(ac, t), va);
        temp(20, at);
        return done(4, at, frame + 20, a, t);
    }
    const float wa = float(ppc::fused(d3, d6, -double(d5 * d4)));
    if (wa <= zero) {
        const float e = d4 - d3, f = d5 - d6;
        if (e >= zero && f >= zero) {
            const float t = e / (e + f);
            const V3 at = sum(scale(vsub(vc, vb), t), vb);
            temp(20, at);
            return done(5, at, frame + 20, b, t);
        }
    }
    const float inverse = float(f32_at(c, c.r[2] - 26260)) / (wc + (wa + wb));
    const float v = wb * inverse, w = wc * inverse;
    const V3 second = scale(ac, w), at = sum(sum(va, scale(ab, v)), second);
    temp(8, second); temp(20, at);
    return done(6, at, frame + 20, frame + 8, w);
}

// 801371B4: the point of the triangle r5 r6 r7 nearest to the point r4, to *r3; *r8 says where it lies (0 1 2 a corner, 3 4 5 an edge, 6 inside).
inline bool closest_point(Ctx& c) {
    const uint32_t sp = c.r[1], frame = sp - 224, out = c.r[3], point = c.r[4], a = c.r[5], b = c.r[6], d = c.r[7], region = c.r[8], lr = c.lr;
    if (uc::rollback_memory_base || !in_ram(frame, 232) || !in_ram(out, 12) || !in_ram(point, 12) || !in_ram(a, 12) || !in_ram(b, 12) || !in_ram(d, 12) ||
        !in_ram(region, 4) || !in_ram(c.r[2] - 26264, 8)) return false;
    for (const uint32_t at : {out, point, a, b, d}) if (overlap(at, 12, frame, 232) || overlap(at, 12, region, 4)) return false;
    if (overlap(region, 4, frame, 232)) return false;
    float_gqr(c);
    uint8_t* const fr = ppc::hp(c, frame);
    auto temp = [fr](uint32_t at, const V3& v) { put_pair(fr + at, wide(v.xy)); put_f32(fr + at + 8, v.z); };
    auto done = [&](uint32_t where, const V3& v, uint32_t r3, uint32_t r4, float f1) {
        gx::note_write_range(region, 4); gx::note_write_range(out, 12);
        put32(ppc::hp(c, region), where);
        uint8_t* const to = ppc::hp(c, out);
        put_pair(to, wide(v.xy)); put_f32(to + 8, v.z);
        c.r[3] = r3; c.r[4] = r4; c.f[1] = c.ps1[1] = f1; c.lr = lr;
        return true;
    };
    const float zero = float(f32_at(c, c.r[2] - 26264));
    const V3 p = vld(c, point), va = vld(c, a), vb = vld(c, b), vc = vld(c, d);
    put32(fr, sp); put32(fr + 228, lr);
    return nearest(c, frame, a, b, zero, p, va, vb, vc, temp, done);
}

// Only four of the seven closest-point vectors survive conditionally. A
// potential hit must leave the accumulated values from earlier misses intact.
struct BoundScratch {
    V3 second{}, edge{}, cp{}, bp{};
    bool wrote_second = false, wrote_edge = false, wrote_cp = false, wrote_bp = false;

    bool miss(Ctx& c, uint32_t at, V3 p, float radius2, float zero) {
        V3 next_second{};
        auto temp = [&](uint32_t offset, V3 v) { if (offset == 8) next_second = v; };
        const auto a = vld(c, at), b = vld(c, at + 12), d = vld(c, at + 24);
        auto done = [&](uint32_t where, V3 v, uint32_t, uint32_t, float) {
            const auto delta = vsub(v, p);
            if (!(vdot(delta, delta) > radius2)) return false;
            if (where == 6) { second = next_second; wrote_second = true; }
            if (where >= 3) { edge = v; wrote_edge = true; }
            if (where == 2 || where >= 4) { cp = vsub(p, d); wrote_cp = true; }
            if (where) { bp = vsub(p, b); wrote_bp = true; }
            return true;
        };
        return nearest(c, 0, 0, 0, zero, p, a, b, d, temp, done);
    }

    void write(uint8_t* out) const {
        auto save = [out](uint32_t offset, V3 v) {
            put_pair(out + offset, wide(v.xy));
            put_f32(out + offset + 8, v.z);
        };
        if (wrote_second) save(0, second);
        if (wrote_edge) save(12, edge);
        if (wrote_cp) save(24, cp);
        if (wrote_bp) save(36, bp);
    }
};

// 80045BDC has already polled for this index. Always run the last callback
// to reproduce its registers and unconditional stack writes.
uint32_t tree_misses(Ctx& c, uint32_t query, uint32_t mesh, uint32_t node,
                     uint32_t indices, uint32_t vertices, uint32_t left,
                     unsigned kinds, TreeCheck* check) {
    const uint32_t last = std::min(left, 2048u - (c.poll_count & 2047u));
    if (last < 2 || uc::rollback_memory_base || c.gqr[0] || !in_ram(query, 4)) return 0;
    const auto vt = ppc::rd32_ram(c, query);
    if (!in_ram(vt, 20)) return 0;
    uint32_t kind, depth, query_size;
    switch (ppc::rd32_ram(c, vt + 16)) {
    case 0x80125788u: kind = 0; depth = 80 + 144; query_size = 32; break;
    case 0x80124BECu: kind = 1; depth = 416 + 64 + 224; query_size = 4125; break;
    case 0x80147C78u: kind = 2; depth = 944 + 208 + 64 + 224; query_size = 988; break;
    default: return 0;
    }
    if (!(kinds & (1u << kind))) return 0;
    const uint32_t frame = c.r[1] - depth;
    const auto safe = [&](uint32_t at, uint32_t size) {
        return in_ram(at, size) && !overlap(at, size, frame, depth + 8);
    };
    if (!in_ram(frame, depth + 8) || !safe(vt, 20) || !safe(query, query_size) ||
        !safe(mesh, 28) || !safe(node, 40) || !safe(indices, 4*last)) return 0;
    const auto tags = ppc::rd32_ram(c, mesh + 24);
    const auto address = [&](uint32_t i) {
        const auto id = ppc::rd32_ram(c, indices + 4*i);
        const auto at = vertices + 36*id;
        return safe(at, 36) && safe(tags + 4*id, 4) ? at : 0u;
    };
    auto output = [&](uint32_t size, float radius2) {
        auto* bytes = ppc::hp(c, frame + 8);
        if (!check) return bytes;
        check->address = frame + 8;
        check->size = size;
        check->kind = kind;
        check->radius2 = radius2;
        std::memcpy(check->expected, bytes, size);
        return check->expected;
    };
    if (kind == 0) {
        if (!safe(c.r[2] - 32304, 12)) return 0;
        MissScratch scratch;
        const auto n = reject_run(c, query + 8, query + 20, 0, last - 1, scratch, address);
        if (!n || !address(n)) return 0;
        scratch.write(output(24, 0));
        return n;
    }
    if (!safe(c.r[2] - 26264, 8) || (kind == 2 && !safe(c.r[2] - 25736, 8))) return 0;
    if (kind == 1 && *ppc::hp(c, query + 4124)) return 0;
    const auto p = vld(c, query + 8);
    const float r = float(f32_at(c, query + (kind == 1 ? 20 : 68)));
    const float zero = float(f32_at(c, c.r[2] - 26264));
    BoundScratch scratch;
    uint32_t i = 0;
    for (; i + 1 < last; ++i) {
        const auto at = address(i);
        if (!at || !scratch.miss(c, at, p, r*r, zero)) break;
    }
    if (!i || !address(i)) return 0;
    scratch.write(output(48, r*r));
    return i;
}

// 80045754: a sphere (centre *r6, radius f1) against the same table of loose triangles: 80124BEC tests one of them, 80125214 records a hit for r4.
// The nearest-point test leaves its seven temporaries on the stack, and only a point inside the face writes all of them. So a run of triangles that are
// out of reach on the x axis can be left out as far as the last one of that kind, whose test writes everything the others would have left behind.
struct SphereSkip {
    struct V { float x, y, z; };
    static float value(const uint8_t* p) { uint32_t w; std::memcpy(&w, p, 4); return std::bit_cast<float>(__builtin_bswap32(w)); }
    static V load(const uint8_t* p) { return {value(p), value(p + 4), value(p + 8)}; }
    static V sub(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    static float dot(V a, V b) { return float(ppc::fused(a.x, b.x, double(a.y * b.y))) + a.z * b.z; }
    static bool interior(V p, const uint8_t* v) {   // the same comparisons and rounding as closest_point, for the constant 0
        const V a = load(v), b = load(v + 12), d = load(v + 24), ab = sub(b, a), ac = sub(d, a);
        const float d1 = dot(ab, sub(p, a)), d2 = dot(ac, sub(p, a));
        if (d1 <= 0 && d2 <= 0) return false;
        const float d3 = dot(ab, sub(p, b)), d4 = dot(ac, sub(p, b));
        if (d3 >= 0 && d4 <= d3) return false;
        if (!(float(ppc::fused(d1, d4, -double(d3 * d2))) > 0)) return false;
        const float d5 = dot(ab, sub(p, d)), d6 = dot(ac, sub(p, d));
        if (d6 >= 0 && d5 <= d6) return false;
        return float(ppc::fused(d5, d2, -double(d1 * d6))) > 0 && float(ppc::fused(d3, d6, -double(d5 * d4))) > 0;
    }
    // The slot to go on with, from `start`; it never passes the next safe point.
    static uint32_t next(Ctx& c, uint32_t frame, const uint8_t* table, uint32_t mask, uint32_t start, uint32_t limit = 1024) {
        if (value(ppc::hp(c, c.r[2] - 26264)) != 0 || *ppc::hp(c, frame + 4132) != 0) return start;
        const uint8_t* const sphere = ppc::hp(c, frame + 16);
        const V p = load(sphere);
        const float r = value(sphere + 12);
        if (!(r > 0 && r < 1000 && std::fabs(p.x) < 10000 && std::fabs(p.y) < 10000 && std::fabs(p.z) < 10000)) return start;
        const float high = p.x + r + 1, low = p.x - r - 1;
        const uint32_t end = std::min(limit, start + 2048u - (c.poll_count & 2047u));
        uint32_t n = 0, last[8] = {};
        for (uint32_t i = start; i < end; ++i) {
            const uint8_t* const slot = table + i * 60;
            __builtin_prefetch(slot + 480);
            if (slot[0] == 0 || slot[1] != mask) continue;
            const float a = value(slot + 24), b = value(slot + 36), d = value(slot + 48);
            if (!((a > high && b > high && d > high) || (a < low && b < low && d < low))) break;
            bool bounded = true;
            for (uint32_t k = 24; k < 60; k += 4) bounded &= std::fabs(value(slot + k)) < 10000;
            if (!bounded) break;
            last[n++ & 7] = i;
        }
        for (uint32_t k = 1; k <= 8 && k < n; ++k) {
            const uint32_t i = last[(n - k) & 7];
            if (interior(p, table + i * 60 + 24)) return i;
        }
        return start;
    }
};
inline bool sphere_scan(Ctx& c) {
    const uint32_t sp = c.r[1], frame = sp - 4192, base = c.r[3], owner = c.r[4], mask = c.r[5], centre = c.r[6], lr = c.lr;
    constexpr uint32_t kSlots = 1024, kSize = 60;
    if (uc::rollback_memory_base || !in_ram(base, 336 + kSlots * kSize) || !in_ram(frame - 704, 4904) || !in_ram(centre, 12) || !in_ram(c.r[2] - 26264, 4) ||
        overlap(base, 336 + kSlots * kSize, frame - 704, 4904) || overlap(centre, 12, frame - 704, 4904)) return false;
    static const bool every = std::getenv("UC_SPHERE_OFF") != nullptr;
    const float radius = float(c.f[1]);
    put32(ppc::hp(c, frame), sp); put32(ppc::hp(c, sp + 4), lr);
    c.r[1] = frame; c.r[3] = frame + 8; c.lr = 0x80045790u;
    uc::call_translated(c, 0x80124A90u);
    const double x = f32_at(c, centre), y = f32_at(c, centre + 4), z = f32_at(c, centre + 8);
    uint8_t* const sphere = ppc::hp(c, frame + 16);
    put_f32(sphere, x); put_f32(sphere + 4, y); put_f32(sphere + 8, z); put_f32(sphere + 12, radius);
    const uint8_t* const table = ppc::hp(c, base + 336);
    bool called = false;
#ifdef UC_VITA_SLOT_LIMIT
    uint32_t limit = every ? kSlots : collision_extent::begin(base, table);
#else
    constexpr uint32_t limit = kSlots;
#endif
    uint32_t polls = c.poll_count, i = every ? 0 : SphereSkip::next(c, frame, table, mask, 0, limit);
    polls += i;
    for (; i < kSlots; ++i) {
#ifdef UC_VITA_SLOT_LIMIT
        if (i >= limit && !collision_extent::resume(table, i, limit, polls, [&](uint32_t at) {
            c.poll_count = at;
            ppc::poll_slow(c);
            return c.poll_count;
        })) break;
#endif
        const uint8_t* const slot = table + i * kSize;
        __builtin_prefetch(slot + 8 * kSize);
        if (slot[0] != 0 && slot[1] == mask) [[unlikely]] {
            const uint32_t at = base + i * kSize;
            c.poll_count = polls;
            c.r[9] = ppc::rd32_ram(c, at + 344);
            c.r[3] = frame + 8; c.r[4] = at + 360; c.r[5] = at + 372; c.r[6] = at + 384; c.r[7] = at + 348; c.r[8] = 0;
            c.f[2] = x; c.lr = 0x800457F8u;
            uc::call_translated(c, 0x80124BECu);
            if (c.r[3] != 0) {
                c.r[3] = frame + 8; c.r[4] = owner; c.lr = 0x8004580Cu;
                uc::call_translated(c, 0x80125214u);
            }
            called = true;
            polls = c.poll_count;
        }
        if (i + 1 < kSlots && (++polls & 0x7FFu) == 0) [[unlikely]] {
            c.poll_count = polls;
            ppc::poll_slow(c);
            polls = c.poll_count;
            if (!every) {
#ifdef UC_VITA_SLOT_LIMIT
                if (limit < kSlots) limit = collision_extent::extent.limit(table);
#endif
                const uint32_t to = SphereSkip::next(c, frame, table, mask, i + 1, limit);
                polls += to - (i + 1);
                i = to - 1;
            }
        }
    }
    c.poll_count = polls;
    if (!called) c.f[1] = y;
    c.f[2] = x;
    c.r[3] = frame + 8; c.r[4] = 0xFFFFFFFFu; c.lr = 0x80045838u;
    uc::call_translated(c, 0x80124B78u);
    c.r[3] = 0; c.r[1] = sp; c.lr = lr;
    return true;
}

inline void slot_scan_original(Ctx& c) { ppc::op_stwu(c, 1, 1, -96); uc::call_indirect(c, 0x80045660u); }
inline void sphere_scan_original(Ctx& c) { ppc::op_stwu(c, 1, 1, -4192); uc::call_indirect(c, 0x80045758u); }
inline void closest_point_original(Ctx& c) { ppc::op_stwu(c, 1, 1, -224); uc::call_indirect(c, 0x801371B8u); }

#ifdef UC_COLLISION_CHECK   // runs the translated body after the native one on the same input and compares; a test build only
struct Check {
    const char* name; unsigned same = 0, refused = 0, skipped = 0, cases[8] = {};
    ~Check() { std::fprintf(stderr, "collision check %s: same %u refused %u skipped %u cases %u %u %u %u %u %u %u\n", name, same, refused, skipped, cases[0], cases[1], cases[2], cases[3], cases[4], cases[5], cases[6]); }
    struct Range { uint32_t at, size; };
    template<size_t N> bool run(Ctx& c, bool (*native)(Ctx&), void (*original)(Ctx&), const Range (&ranges)[N]) {
        std::vector<uint8_t> before[N], after[N];
        for (size_t i = 0; i < N; ++i) { const uint8_t* p = ppc::hp(c, ranges[i].at); before[i].assign(p, p + ranges[i].size); }
        const Ctx start = c;
        if (!native(c)) { ++refused; return false; }
        const Ctx end = c;
        for (size_t i = 0; i < N; ++i) { uint8_t* p = ppc::hp(c, ranges[i].at); after[i].assign(p, p + ranges[i].size); }
        for (size_t i = 0; i < N; ++i) std::memcpy(ppc::hp(c, ranges[i].at), before[i].data(), ranges[i].size);
        c = start;
        original(c);
        bool ok = c.r[1] == end.r[1] && c.r[3] == end.r[3] && c.r[4] == end.r[4] && c.lr == end.lr && c.poll_count == end.poll_count && std::memcmp(&c.f[1], &end.f[1], 8) == 0 &&
                  std::memcmp(c.r + 14, end.r + 14, 18 * 4) == 0;
        for (size_t i = 0; i < N; ++i) {
            const uint8_t* p = ppc::hp(c, ranges[i].at);
            for (uint32_t k = 0; k < ranges[i].size; ++k) if (p[k] != after[i][k]) { std::fprintf(stderr, "%s: byte %u of range %zu\n", name, k, i); ok = false; break; }
        }
        if (!ok) { std::fprintf(stderr, "collision check %s differs after %u: r3 %08X %08X r4 %08X %08X lr %08X %08X polls %u %u f1 %g %g\n", name, same, c.r[3], end.r[3], c.r[4], end.r[4], c.lr, end.lr, c.poll_count, end.poll_count, c.f[1], end.f[1]); std::abort(); }
        ++same;
        return true;
    }
};
#endif
}  // namespace collision

void hle_CollisionSlotScan(Ctx& c) {
#ifndef UC_TRACE_MEM
    static const bool off = std::getenv("UC_COLLISION_OFF") != nullptr;
#ifdef UC_COLLISION_CHECK
    static collision::Check check{"slot scan"};
    if ((c.poll_count & 0x7FFu) + 1200 >= 0x800u) ++check.skipped;   // a safe point runs other guest code: not repeatable
    else if (check.run(c, collision::slot_scan, collision::slot_scan_original, {{c.r[1] - 4096, 4104}, {c.r[4], 3700}})) { ++check.cases[c.r[3] ? 1 : 0]; return; }
#endif
    if (!off && collision::slot_scan(c)) return;
#endif
    collision::slot_scan_original(c);
}
void hle_ClosestPointTriangle(Ctx& c) {
#ifndef UC_TRACE_MEM
    static const bool off = std::getenv("UC_COLLISION_OFF") != nullptr;
#ifdef UC_COLLISION_CHECK
    static collision::Check check{"closest point"};
    const uint32_t region = c.r[8];
    if (check.run(c, collision::closest_point, collision::closest_point_original, {{c.r[1] - 512, 520}, {c.r[3], 12}, {region, 4}})) { ++check.cases[ppc::rd32_ram(c, region) & 7]; return; }
#endif
    if (!off && collision::closest_point(c)) return;
#endif
    collision::closest_point_original(c);
}
void hle_CollisionSphereScan(Ctx& c) {
#ifndef UC_TRACE_MEM
    static const bool off = std::getenv("UC_COLLISION_OFF") != nullptr;
#ifdef UC_COLLISION_CHECK
    static collision::Check check{"sphere scan"};
    if ((c.poll_count & 0x7FFu) + 1200 >= 0x800u) ++check.skipped;
    else if (check.run(c, collision::sphere_scan, collision::sphere_scan_original, {{c.r[1] - 8192, 8200}, {c.r[4], 3700}})) return;
#endif
    if (!off && collision::sphere_scan(c)) return;
#endif
    collision::sphere_scan_original(c);
}
