#pragma once
// Operations of the translator's Vita mode (translator --target vita, common/translator/emit_vita.cpp). The normal translation keeps every guest register in
// ppc::Ctx and works on it with ppc_rt.h; here a translated function works on a local copy (ppcv::L), which the compiler splits into host registers, and the
// translator emits the moves between the two around calls. Differences from ppc_rt.h, all of them only in this mode:
//  - a register that a function uses only for single precision is a pair of 32-bit floats (the mask S of L); the others stay doubles
//  - guest memory is reached through a constant table by the top address byte; there is no hardware test except in functions marked HW
//  - XER[SO] and XER[OV] stay in the context, and an integer compare reads SO as 0 (the translator has no instruction that sets it)
// UC_VITA_AUDIT checks at run time what the mode takes for granted (docs/spikes/V1-vita-cpu-and-translator.md).
#ifdef UC_GX_STREAM
#include "gx_stream.h"
#endif
#include "ppc_rt.h"
#include <utility>
#ifndef UC_VITA_CODE
#error "code translated with --target vita needs UC_VITA_CODE in the whole program (runtime/dispatch.cpp)"
#endif
#ifdef __clang__
#define UC_VITA_COLD __attribute__((optnone, noinline))
#else
#define UC_VITA_COLD __attribute__((optimize("O1"), noinline))
#endif

namespace ppcv {
using ppc::Ctx;
#ifdef UC_VITA_AUDIT
void audit_rounding(int fpr);        // reports a double that a function takes for a single
void audit_region(uint32_t base, uint32_t ea);   // reports an access whose base register belongs to other memory than its address
void audit_hardware(uint32_t ea);   // reports a hardware access in a function that is not marked HW
#endif
#ifdef UC_VITA_MEMORY
extern "C" { extern uint8_t uc_mem1[], uc_mem2[], uc_locked_cache[]; extern const uintptr_t uc_guest_delta[256]; }   // guest_mem_compact.cpp
#endif

template <uint32_t S, bool HW> struct L {
    uint32_t r[32];
    double f[32], p[32];    // ps0 and ps1 of the registers outside S
    float s[32], q[32];     // of those in S
    bool lt[8], gt[8], eq[8], so[8];
    bool ca;
    uint32_t ctr;
    Ctx& g;
#ifdef UC_VITA_POISON
    // tests (vitacheck_gen): a recognisable value instead of zero, so that a read of a local nothing loaded shows
    PPC_INLINE explicit L(Ctx& c) : g(c) { UC_VITA_POISON(*this); }
#else
    PPC_INLINE explicit L(Ctx& c) : r{}, f{}, p{}, s{}, q{}, lt{}, gt{}, eq{}, so{}, ca(false), ctr(0), g(c) {}
#endif
    static constexpr bool hw = HW;
    static PPC_INLINE bool single(int i) { return (S >> i) & 1; }
    PPC_INLINE double d0(int i) const { return single(i) ? double(s[i]) : f[i]; }
    PPC_INLINE double d1(int i) const { return single(i) ? double(q[i]) : p[i]; }
    PPC_INLINE float s0(int i) const { return single(i) ? s[i] : float(f[i]); }
    PPC_INLINE float s1(int i) const { return single(i) ? q[i] : float(p[i]); }
    PPC_INLINE void set0(int i, double v) { if (single(i)) s[i] = float(v); else f[i] = v; }
    PPC_INLINE void set1(int i, double v) { if (single(i)) q[i] = float(v); else p[i] = v; }
    PPC_INLINE void set0(int i, float v) { if (single(i)) s[i] = v; else f[i] = double(v); }
    PPC_INLINE void set1(int i, float v) { if (single(i)) q[i] = v; else p[i] = double(v); }
    PPC_INLINE void both(int i, float v) { set0(i, v); set1(i, v); }
    PPC_INLINE void pair(int i, float a, float b) { set0(i, a); set1(i, b); }
    // moves between the context and the local copy
    PPC_INLINE void cr_in(int i) { const uint8_t v = g.cr[i]; lt[i] = v & 8; gt[i] = v & 4; eq[i] = v & 2; so[i] = v & 1; }
    PPC_INLINE void cr_out(int i) { g.cr[i] = uint8_t(lt[i] << 3 | gt[i] << 2 | eq[i] << 1 | int(so[i])); }
};
#define C_ template <uint32_t S, bool HW> PPC_INLINE

// ---- memory ----
// The table is indexed by the base register where there is one: the accesses through one pointer then share a single lookup. An object never crosses from one
// kind of memory into another, and a base just outside its block finds the block's entry too (guest_mem_compact.cpp).
C_ uint8_t* hp(L<S, HW>& c, uint32_t base, uint32_t ea) {
#ifdef UC_VITA_MEMORY
#ifdef UC_VITA_AUDIT
    if (uc_guest_delta[base >> 24] != uc_guest_delta[ea >> 24]) [[unlikely]] audit_region(base, ea);
#endif
    return reinterpret_cast<uint8_t*>(uc_guest_delta[base >> 24] + ea);
#else
    (void)base; return c.g.mem + ea;
#endif
}
C_ bool hardware(L<S, HW>& c, uint32_t ea) {
    if (HW) return ppc::is_mmio(ea);
#ifdef UC_VITA_AUDIT
    if (ppc::is_mmio(ea)) [[unlikely]] { audit_hardware(ea); return true; }
#endif
    return false;
}
C_ uint32_t rd32(L<S, HW>& c, uint32_t b, uint32_t e) { if (hardware(c, e)) [[unlikely]] return ppc::mmio_read(e, 4); UC_MT_READ(e, 4); uint32_t v; std::memcpy(&v, hp(c, b, e), 4); return _byteswap_ulong(v); }
C_ uint32_t rd16(L<S, HW>& c, uint32_t b, uint32_t e) { if (hardware(c, e)) [[unlikely]] return ppc::mmio_read(e, 2); UC_MT_READ(e, 2); uint16_t v; std::memcpy(&v, hp(c, b, e), 2); return _byteswap_ushort(v); }
C_ uint32_t rd8(L<S, HW>& c, uint32_t b, uint32_t e) { if (hardware(c, e)) [[unlikely]] return ppc::mmio_read(e, 1); UC_MT_READ(e, 1); return *hp(c, b, e); }
#ifdef UC_GX_STREAM   // runtime/gx_write_watch.h
PPC_INLINE void note(uint32_t) {}
#else
PPC_INLINE void note(uint32_t e) { gx::page_epoch[(e & 0x3FFFFFFFu) >> 12] = gx::write_epoch; }
#endif
PPC_INLINE void note(uint32_t e, uint32_t last) { note(e); if ((e & 0xFFFu) + last > 0xFFFu) [[unlikely]] note(e + last); }
// A store to the hardware. The graphics port takes nearly all of them, and its address is a constant in the code that uses it.
PPC_INLINE void port(ppc::Ctx& g, uint32_t e, int size, uint32_t v) {
    (void)g;
#ifdef UC_GX_STREAM
    if (e - 0xCC008000u < 8) {   // a pair writes its second word at +4
        uc::gx_stream_write(*g.gx, size, v); return; }
#endif
    ppc::mmio_write(e, size, v);
}
// W: 0 = mark the page for the texture and mesh caches, 1 = already marked (a store group) or the stack
template <int W, uint32_t S, bool HW> PPC_INLINE void wr32(L<S, HW>& c, uint32_t b, uint32_t e, uint32_t v) { if (hardware(c, e)) [[unlikely]] { port(c.g, e, 4, v); return; } UC_MT_WRITE(e, 4); if (!W) note(e, 3); v = _byteswap_ulong(v); std::memcpy(hp(c, b, e), &v, 4); }
template <int W, uint32_t S, bool HW> PPC_INLINE void wr16(L<S, HW>& c, uint32_t b, uint32_t e, uint32_t v) { if (hardware(c, e)) [[unlikely]] { port(c.g, e, 2, v & 0xFFFF); return; } UC_MT_WRITE(e, 2); if (!W) note(e, 1); uint16_t h = _byteswap_ushort(uint16_t(v)); std::memcpy(hp(c, b, e), &h, 2); }
template <int W, uint32_t S, bool HW> PPC_INLINE void wr8(L<S, HW>& c, uint32_t b, uint32_t e, uint32_t v) { if (hardware(c, e)) [[unlikely]] { port(c.g, e, 1, v & 0xFF); return; } UC_MT_WRITE(e, 1); if (!W) note(e); *hp(c, b, e) = uint8_t(v); }
C_ uint32_t base(L<S, HW>& c, int a) { return a ? c.r[a] : 0u; }
C_ void note_stores(L<S, HW>& c, int a, int32_t lo, uint32_t span) { const uint32_t at = c.r[a] + uint32_t(lo); if (HW && __builtin_constant_p(at) && ppc::is_mmio(at)) return; note(at); note(at + span - 1); }
C_ void poll(L<S, HW>& c) { ppc::poll(c.g); }

// ---- condition register ----
C_ bool bit(L<S, HW>& c, int b) { const int f = b >> 2; return (b & 3) == 0 ? c.lt[f] : (b & 3) == 1 ? c.gt[f] : (b & 3) == 2 ? c.eq[f] : c.so[f]; }
C_ void set_bit(L<S, HW>& c, int b, bool v) { const int f = b >> 2; if ((b & 3) == 0) c.lt[f] = v; else if ((b & 3) == 1) c.gt[f] = v; else if ((b & 3) == 2) c.eq[f] = v; else c.so[f] = v; }
C_ void field(L<S, HW>& c, int f, uint32_t v) { c.lt[f] = v & 8; c.gt[f] = v & 4; c.eq[f] = v & 2; c.so[f] = v & 1; }
C_ uint32_t field(L<S, HW>& c, int f) { return uint32_t(c.lt[f]) << 3 | uint32_t(c.gt[f]) << 2 | uint32_t(c.eq[f]) << 1 | uint32_t(c.so[f]); }
C_ void rc_set(L<S, HW>& c, uint32_t v, bool rc) { if (rc) { c.lt[0] = int32_t(v) < 0; c.gt[0] = int32_t(v) > 0; c.eq[0] = v == 0; c.so[0] = false; } }
C_ void fp_rc(L<S, HW>& c, bool rc) { if (rc) field(c, 1, c.g.fpscr >> 28); }
#define CR_OP(nm, E) C_ void op_##nm(L<S, HW>& c, int t, int a, int b) { const bool x = bit(c, a), y = bit(c, b); set_bit(c, t, E); }
CR_OP(crand, x & y) CR_OP(crandc, x & !y) CR_OP(cror, x | y) CR_OP(crorc, x | !y) CR_OP(crnand, !(x & y)) CR_OP(crnor, !(x | y))
C_ void op_crxor(L<S, HW>& c, int t, int a, int b) { set_bit(c, t, a == b ? false : bit(c, a) ^ bit(c, b)); }
C_ void op_creqv(L<S, HW>& c, int t, int a, int b) { set_bit(c, t, a == b ? true : !(bit(c, a) ^ bit(c, b))); }
C_ void op_mcrf(L<S, HW>& c, int d, int s) { c.lt[d] = c.lt[s]; c.gt[d] = c.gt[s]; c.eq[d] = c.eq[s]; c.so[d] = c.so[s]; }
template <int M, uint32_t S, bool HW> PPC_INLINE void op_mfcr(L<S, HW>& c, int t) {   // M: the fields somebody reads
    [&]<int... I>(std::integer_sequence<int, I...>) { c.r[t] = ((M >> I & 1 ? field(c, I) << (28 - 4 * I) : 0u) | ...); }(std::make_integer_sequence<int, 8>{});
}
C_ void op_mtcrf(L<S, HW>& c, int crm, int rs) {
    [&]<int... I>(std::integer_sequence<int, I...>) { ((crm & (0x80 >> I) ? field(c, I, c.r[rs] >> (28 - 4 * I)) : void()), ...); }(std::make_integer_sequence<int, 8>{});
}
C_ void op_mcrxr(L<S, HW>& c, int d) { field(c, d, uint32_t(c.g.xer_so) << 3 | uint32_t(c.g.xer_ov) << 2 | uint32_t(c.ca) << 1); c.g.xer_so = c.g.xer_ov = 0; c.ca = false; }

// ---- integer ----
C_ void op_addi(L<S, HW>& c, int d, int a, int32_t i) { c.r[d] = base(c, a) + uint32_t(i); }
C_ void op_addis(L<S, HW>& c, int d, int a, int32_t i) { c.r[d] = base(c, a) + (uint32_t(i) << 16); }
C_ void op_addic(L<S, HW>& c, int d, int a, int32_t i) { const uint32_t x = c.r[a], r = x + uint32_t(i); c.ca = r < x; c.r[d] = r; }
C_ void op_addic_(L<S, HW>& c, int d, int a, int32_t i) { op_addic(c, d, a, i); rc_set(c, c.r[d], true); }
C_ void op_subfic(L<S, HW>& c, int d, int a, int32_t i) { const uint32_t x = c.r[a]; c.ca = uint32_t(i) >= x; c.r[d] = uint32_t(i) - x; }
C_ void op_add(L<S, HW>& c, int d, int a, int b, bool rc) { c.r[d] = c.r[a] + c.r[b]; rc_set(c, c.r[d], rc); }
C_ void op_addc(L<S, HW>& c, int d, int a, int b, bool rc) { const uint32_t x = c.r[a], r = x + c.r[b]; c.ca = r < x; c.r[d] = r; rc_set(c, r, rc); }
C_ void carry_sum(L<S, HW>& c, int d, uint32_t x, uint32_t y, bool rc) { const uint64_t s = uint64_t(x) + y + uint32_t(c.ca); c.ca = (s >> 32) != 0; c.r[d] = uint32_t(s); rc_set(c, c.r[d], rc); }
C_ void op_adde(L<S, HW>& c, int d, int a, int b, bool rc) { carry_sum(c, d, c.r[a], c.r[b], rc); }
C_ void op_addze(L<S, HW>& c, int d, int a, bool rc) { carry_sum(c, d, c.r[a], 0u, rc); }
C_ void op_addme(L<S, HW>& c, int d, int a, bool rc) { carry_sum(c, d, c.r[a], 0xFFFFFFFFu, rc); }
C_ void op_subf(L<S, HW>& c, int d, int a, int b, bool rc) { c.r[d] = c.r[b] - c.r[a]; rc_set(c, c.r[d], rc); }
C_ void op_subfc(L<S, HW>& c, int d, int a, int b, bool rc) { const uint32_t x = c.r[a], y = c.r[b]; c.ca = y >= x; c.r[d] = y - x; rc_set(c, c.r[d], rc); }
C_ void op_subfe(L<S, HW>& c, int d, int a, int b, bool rc) { carry_sum(c, d, ~c.r[a], c.r[b], rc); }
C_ void op_subfze(L<S, HW>& c, int d, int a, bool rc) { carry_sum(c, d, ~c.r[a], 0u, rc); }
C_ void op_subfme(L<S, HW>& c, int d, int a, bool rc) { carry_sum(c, d, ~c.r[a], 0xFFFFFFFFu, rc); }
C_ void op_neg(L<S, HW>& c, int d, int a, bool rc) { c.r[d] = 0u - c.r[a]; rc_set(c, c.r[d], rc); }
C_ void op_mulli(L<S, HW>& c, int d, int a, int32_t i) { c.r[d] = c.r[a] * uint32_t(i); }
C_ void op_mullw(L<S, HW>& c, int d, int a, int b, bool rc) { c.r[d] = c.r[a] * c.r[b]; rc_set(c, c.r[d], rc); }
C_ void op_mulhw(L<S, HW>& c, int d, int a, int b, bool rc) { c.r[d] = uint32_t((int64_t(int32_t(c.r[a])) * int32_t(c.r[b])) >> 32); rc_set(c, c.r[d], rc); }
C_ void op_mulhwu(L<S, HW>& c, int d, int a, int b, bool rc) { c.r[d] = uint32_t((uint64_t(c.r[a]) * c.r[b]) >> 32); rc_set(c, c.r[d], rc); }
C_ void op_divw(L<S, HW>& c, int d, int a, int b, bool rc) {
    const int32_t x = int32_t(c.r[a]), y = int32_t(c.r[b]);
    c.r[d] = (y == 0 || (x == INT32_MIN && y == -1)) ? (x < 0 ? 0xFFFFFFFFu : 0u) : uint32_t(x / y); rc_set(c, c.r[d], rc);
}
C_ void op_divwu(L<S, HW>& c, int d, int a, int b, bool rc) { c.r[d] = c.r[b] ? c.r[a] / c.r[b] : 0u; rc_set(c, c.r[d], rc); }
#define LOGIC(nm, E) C_ void op_##nm(L<S, HW>& c, int s, int a, int b, bool rc) { const uint32_t x = c.r[s], y = c.r[b]; c.r[a] = E; rc_set(c, c.r[a], rc); }
LOGIC(and, x & y) LOGIC(andc, x & ~y) LOGIC(or, x | y) LOGIC(orc, x | ~y) LOGIC(xor, x ^ y) LOGIC(nor, ~(x | y)) LOGIC(nand, ~(x & y)) LOGIC(eqv, ~(x ^ y))
LOGIC(slw, y & 32 ? 0u : x << (y & 31)) LOGIC(srw, y & 32 ? 0u : x >> (y & 31))
#undef LOGIC
#define LOGIC_I(nm, E, RC) C_ void op_##nm(L<S, HW>& c, int s, int a, uint32_t i) { const uint32_t x = c.r[s]; c.r[a] = E; rc_set(c, c.r[a], RC); }
LOGIC_I(ori, x | i, false) LOGIC_I(oris, x | (i << 16), false) LOGIC_I(xori, x ^ i, false) LOGIC_I(xoris, x ^ (i << 16), false) LOGIC_I(andi_, x & i, true) LOGIC_I(andis_, x & (i << 16), true)
#undef LOGIC_I
C_ void op_extsb(L<S, HW>& c, int s, int a, bool rc) { c.r[a] = uint32_t(int32_t(int8_t(c.r[s]))); rc_set(c, c.r[a], rc); }
C_ void op_extsh(L<S, HW>& c, int s, int a, bool rc) { c.r[a] = uint32_t(int32_t(int16_t(c.r[s]))); rc_set(c, c.r[a], rc); }
C_ void op_cntlzw(L<S, HW>& c, int s, int a, bool rc) { const uint32_t v = c.r[s]; c.r[a] = v ? uint32_t(__builtin_clz(v)) : 32u; rc_set(c, c.r[a], rc); }
C_ void shift_right(L<S, HW>& c, int s, int a, uint32_t n, bool rc) {
    const int32_t v = int32_t(c.r[s]);
    if (n >= 32) { c.r[a] = uint32_t(v >> 31); c.ca = v < 0; } else { c.r[a] = uint32_t(v >> n); c.ca = v < 0 && (uint32_t(v) & ((1u << n) - 1)) != 0; }
    rc_set(c, c.r[a], rc);
}
C_ void op_sraw(L<S, HW>& c, int s, int a, int b, bool rc) { shift_right(c, s, a, c.r[b] & 0x3F, rc); }
C_ void op_srawi(L<S, HW>& c, int s, int a, int sh, bool rc) { shift_right(c, s, a, uint32_t(sh), rc); }
C_ void op_rlwinm(L<S, HW>& c, int s, int a, int sh, int mb, int me, bool rc) { c.r[a] = ppc::rotl32(c.r[s], uint32_t(sh)) & ppc::mask32(mb, me); rc_set(c, c.r[a], rc); }
C_ void op_rlwnm(L<S, HW>& c, int s, int a, int b, int mb, int me, bool rc) { c.r[a] = ppc::rotl32(c.r[s], c.r[b]) & ppc::mask32(mb, me); rc_set(c, c.r[a], rc); }
C_ void op_rlwimi(L<S, HW>& c, int s, int a, int sh, int mb, int me, bool rc) { const uint32_t m = ppc::mask32(mb, me); c.r[a] = (ppc::rotl32(c.r[s], uint32_t(sh)) & m) | (c.r[a] & ~m); rc_set(c, c.r[a], rc); }
#define COMPARE(nm, T, B, Y) C_ void op_##nm(L<S, HW>& c, int f, int a, B b) { const T x = T(c.r[a]), y = T(Y); c.lt[f] = x < y; c.gt[f] = x > y; c.eq[f] = x == y; c.so[f] = false; }
COMPARE(cmp, int32_t, int, c.r[b]) COMPARE(cmpl, uint32_t, int, c.r[b]) COMPARE(cmpi, int32_t, int32_t, b) COMPARE(cmpli, uint32_t, uint32_t, b)
#undef COMPARE

// ---- special registers: LR and everything rare live in the context ----
C_ void op_mfspr(L<S, HW>& c, int t, uint32_t s) {
    if (s == 8) c.r[t] = c.g.lr; else if (s == 9) c.r[t] = c.ctr;
    else if (s == 1) c.r[t] = uint32_t(c.g.xer_so) << 31 | uint32_t(c.g.xer_ov) << 30 | uint32_t(c.ca) << 29;
    else if (s >= 912 && s < 920) c.r[t] = c.g.gqr[s - 912]; else c.r[t] = c.g.spr[s & 1023];
}
C_ void op_mtspr(L<S, HW>& c, int t, uint32_t s) {
    const uint32_t v = c.r[t];
    if (s == 8) c.g.lr = v; else if (s == 9) c.ctr = v;
    else if (s == 1) { c.g.xer_so = uint8_t(v >> 31); c.g.xer_ov = (v >> 30) & 1; c.ca = (v >> 29) & 1; }
    else if (s >= 912 && s < 920) c.g.gqr[s - 912] = v; else c.g.spr[s & 1023] = v;
}
C_ void op_mftb(L<S, HW>& c, int t, uint32_t tbr) { const uint64_t tb = ppc::timebase(); c.r[t] = tbr == 269 ? uint32_t(tb >> 32) : uint32_t(tb); }
C_ void op_mfmsr(L<S, HW>& c, int t) { c.r[t] = c.g.msr; }
C_ void op_mtmsr(L<S, HW>& c, int t) { c.g.msr = c.r[t]; }
C_ void op_isync(L<S, HW>&) {}
C_ void op_sync(L<S, HW>&) { _ReadWriteBarrier(); }
C_ void op_eieio(L<S, HW>&) { _ReadWriteBarrier(); }
#define NOTHING(nm) C_ void op_##nm(L<S, HW>&, int, int) {}
#ifdef UC_GX_STREAM   // runtime/gx_write_watch.h
C_ void op_dcbf(L<S, HW>& c, int a, int b) { gx::note_device_write((base(c, a) + c.r[b]) & ~31u, 32); }
C_ void op_dcbst(L<S, HW>& c, int a, int b) { gx::note_device_write((base(c, a) + c.r[b]) & ~31u, 32); }
#else
NOTHING(dcbf) NOTHING(dcbst)
#endif
NOTHING(dcbi) NOTHING(dcbt) NOTHING(dcbtst) NOTHING(icbi)
#undef NOTHING
C_ void op_tw(L<S, HW>&, int, int, int) {}
C_ void op_twi(L<S, HW>&, int, int, int32_t) {}

// ---- loads and stores ----
#define LOADS(nm, RD, CV) \
    C_ void op_##nm(L<S, HW>& c, int t, int a, int32_t d) { const uint32_t b = base(c, a); c.r[t] = CV(RD(c, b, b + uint32_t(d))); } \
    C_ void op_##nm##u(L<S, HW>& c, int t, int a, int32_t d) { const uint32_t b = c.r[a], e = b + uint32_t(d); c.r[t] = CV(RD(c, b, e)); c.r[a] = e; } \
    C_ void op_##nm##x(L<S, HW>& c, int t, int a, int b) { const uint32_t e = base(c, a) + c.r[b]; c.r[t] = CV(RD(c, e, e)); } \
    C_ void op_##nm##ux(L<S, HW>& c, int t, int a, int b) { const uint32_t e = c.r[a] + c.r[b]; c.r[t] = CV(RD(c, e, e)); c.r[a] = e; }
LOADS(lwz, rd32, PPC_ID) LOADS(lbz, rd8, PPC_ID) LOADS(lhz, rd16, PPC_ID) LOADS(lha, rd16, PPC_SX16)
#undef LOADS
#define STORES(nm, WR) \
    C_ void op_##nm(L<S, HW>& c, int t, int a, int32_t d) { const uint32_t b = base(c, a); if (a == 1) WR<1>(c, b, b + uint32_t(d), c.r[t]); else WR<0>(c, b, b + uint32_t(d), c.r[t]); } \
    C_ void op_##nm##_nb(L<S, HW>& c, int t, int a, int32_t d) { const uint32_t b = base(c, a); WR<1>(c, b, b + uint32_t(d), c.r[t]); } \
    C_ void op_##nm##u(L<S, HW>& c, int t, int a, int32_t d) { const uint32_t b = c.r[a], e = b + uint32_t(d); if (a == 1) WR<1>(c, b, e, c.r[t]); else WR<0>(c, b, e, c.r[t]); c.r[a] = e; } \
    C_ void op_##nm##x(L<S, HW>& c, int t, int a, int b) { const uint32_t e = base(c, a) + c.r[b]; WR<0>(c, e, e, c.r[t]); } \
    C_ void op_##nm##ux(L<S, HW>& c, int t, int a, int b) { const uint32_t e = c.r[a] + c.r[b]; WR<0>(c, e, e, c.r[t]); c.r[a] = e; }
STORES(stw, wr32) STORES(stb, wr8) STORES(sth, wr16)
#undef STORES
C_ void op_lwbrx(L<S, HW>& c, int t, int a, int b) { const uint32_t e = base(c, a) + c.r[b]; c.r[t] = _byteswap_ulong(rd32(c, e, e)); }
C_ void op_lhbrx(L<S, HW>& c, int t, int a, int b) { const uint32_t e = base(c, a) + c.r[b]; c.r[t] = _byteswap_ushort(uint16_t(rd16(c, e, e))); }
C_ void op_stwbrx(L<S, HW>& c, int t, int a, int b) { const uint32_t e = base(c, a) + c.r[b]; wr32<0>(c, e, e, _byteswap_ulong(c.r[t])); }
C_ void op_sthbrx(L<S, HW>& c, int t, int a, int b) { const uint32_t e = base(c, a) + c.r[b]; wr16<0>(c, e, e, _byteswap_ushort(uint16_t(c.r[t]))); }
template <int T, uint32_t S, bool HW> PPC_INLINE void op_lmw(L<S, HW>& c, int a, int32_t d) {
    const uint32_t b = base(c, a), e = b + uint32_t(d);
    [&]<int... I>(std::integer_sequence<int, I...>) { ((c.r[T + I] = rd32(c, b, e + 4u * I)), ...); }(std::make_integer_sequence<int, 32 - T>{});
}
template <int T, uint32_t S, bool HW> PPC_INLINE void op_stmw(L<S, HW>& c, int a, int32_t d) {
    const uint32_t b = base(c, a), e = b + uint32_t(d);
    if (a != 1) { note(e); note(e + 4u * (32 - T) - 1); }
    [&]<int... I>(std::integer_sequence<int, I...>) { (wr32<1>(c, b, e + 4u * I, c.r[T + I]), ...); }(std::make_integer_sequence<int, 32 - T>{});
}
C_ void op_lwarx(L<S, HW>& c, int t, int a, int b) { const uint32_t e = base(c, a) + c.r[b]; c.g.reserve_addr = e | 1u; c.r[t] = rd32(c, e, e); }
C_ void op_stwcx_(L<S, HW>& c, int t, int a, int b) {
    const uint32_t e = base(c, a) + c.r[b]; const bool ok = c.g.reserve_addr == (e | 1u);
    if (ok) wr32<0>(c, e, e, c.r[t]);
    c.g.reserve_addr = 0; field(c, 0, ok ? 2 : 0);
}
C_ void op_dcbz(L<S, HW>& c, int a, int b) { const uint32_t e = (base(c, a) + c.r[b]) & ~31u; UC_MT_WRITE(e, 32); note(e); std::memset(hp(c, e, e), 0, 32); }
C_ void op_dcbz_l(L<S, HW>& c, int a, int b) { op_dcbz(c, a, b); }

// ---- floating point ----
PPC_INLINE float f32(uint32_t bits) { float f; std::memcpy(&f, &bits, 4); return f; }
PPC_INLINE uint32_t bits(float f) { uint32_t b; std::memcpy(&b, &f, 4); return b; }
C_ uint64_t rd64(L<S, HW>& c, uint32_t b, uint32_t e) { const uint64_t hi = rd32(c, b, e); return hi << 32 | rd32(c, b, e + 4); }
template <int W, uint32_t S, bool HW> PPC_INLINE void wr64(L<S, HW>& c, uint32_t b, uint32_t e, uint64_t v) { if (!W && !hardware(c, e)) note(e, 7); wr32<1>(c, b, e, uint32_t(v >> 32)); wr32<1>(c, b, e + 4, uint32_t(v)); }
PPC_INLINE double f64(uint64_t v) { double d; std::memcpy(&d, &v, 8); return d; }
PPC_INLINE uint64_t bits(double d) { uint64_t v; std::memcpy(&v, &d, 8); return v; }
// X = instruction suffix, B = type of the last operand, O = the base for the table lookup, E = the address, AFTER = the base register update
#define FP_LOADS(X, B, O, E, AFTER) \
    C_ void op_lfs##X(L<S, HW>& c, int t, int a, B b) { const uint32_t o = O, e = E; c.both(t, f32(rd32(c, o, e))); AFTER; } \
    C_ void op_lfd##X(L<S, HW>& c, int t, int a, B b) { const uint32_t o = O, e = E; c.set0(t, f64(rd64(c, o, e))); AFTER; }
#define FP_STORES(X, B, O, E, MARKED, AFTER) \
    C_ void op_stfs##X(L<S, HW>& c, int t, int a, B b) { const uint32_t o = O, e = E; if (MARKED) wr32<1>(c, o, e, bits(c.s0(t))); else wr32<0>(c, o, e, bits(c.s0(t))); AFTER; } \
    C_ void op_stfd##X(L<S, HW>& c, int t, int a, B b) { const uint32_t o = O, e = E; if (MARKED) wr64<1>(c, o, e, bits(c.d0(t))); else wr64<0>(c, o, e, bits(c.d0(t))); AFTER; }
FP_LOADS(, int32_t, base(c, a), o + uint32_t(b), (void)0)
FP_LOADS(u, int32_t, c.r[a], o + uint32_t(b), c.r[a] = e)
FP_LOADS(x, int, base(c, a) + c.r[b], o, (void)0)
FP_LOADS(ux, int, c.r[a] + c.r[b], o, c.r[a] = e)
FP_STORES(, int32_t, base(c, a), o + uint32_t(b), a == 1, (void)0)
FP_STORES(_nb, int32_t, base(c, a), o + uint32_t(b), true, (void)0)
FP_STORES(u, int32_t, c.r[a], o + uint32_t(b), a == 1, c.r[a] = e)
FP_STORES(x, int, base(c, a) + c.r[b], o, false, (void)0)
FP_STORES(ux, int, c.r[a] + c.r[b], o, false, c.r[a] = e)
#undef FP_LOADS
#undef FP_STORES
C_ void op_stfiwx(L<S, HW>& c, int t, int a, int b) { const uint32_t e = base(c, a) + c.r[b]; wr32<0>(c, e, e, uint32_t(bits(c.d0(t)))); }

// x*z+y of a single-precision instruction. UC_VITA_F32_FMA rounds the product to 32 bits (one multiply and one add of the CPU); without it the product is exact, as in ppc_rt.h.
C_ float madd(L<S, HW>&, bool single, float x, float z, float y, double dx, double dz, double dy) {
#ifdef UC_VITA_F32_FMA
    if (single) return x * z + y;
#endif
    return float(ppc::fused(dx, dz, dy));
}
#define SINGLE_BIN(nm, OP) C_ void op_##nm(L<S, HW>& c, int t, int a, int b, bool rc) { c.both(t, c.single(a) && c.single(b) ? c.s0(a) OP c.s0(b) : float(c.d0(a) OP c.d0(b))); fp_rc(c, rc); }
SINGLE_BIN(fadds, +) SINGLE_BIN(fsubs, -) SINGLE_BIN(fdivs, /) SINGLE_BIN(fmuls, *)
#undef SINGLE_BIN
#define DOUBLE_BIN(nm, OP) C_ void op_##nm(L<S, HW>& c, int t, int a, int b, bool rc) { c.set0(t, c.d0(a) OP c.d0(b)); fp_rc(c, rc); }
DOUBLE_BIN(fadd, +) DOUBLE_BIN(fsub, -) DOUBLE_BIN(fdiv, /) DOUBLE_BIN(fmul, *)
#undef DOUBLE_BIN
#define FMA_(nm, SIGN, N) \
    C_ void op_##nm(L<S, HW>& c, int t, int a, int b, int m, bool rc) { c.set0(t, N ppc::fused(c.d0(a), c.d0(m), SIGN c.d0(b))); fp_rc(c, rc); } \
    C_ void op_##nm##s(L<S, HW>& c, int t, int a, int b, int m, bool rc) { c.both(t, N madd(c, c.single(a) && c.single(b) && c.single(m), c.s0(a), c.s0(m), SIGN c.s0(b), c.d0(a), c.d0(m), SIGN c.d0(b))); fp_rc(c, rc); }
FMA_(fmadd, , ) FMA_(fmsub, -, ) FMA_(fnmadd, , -) FMA_(fnmsub, -, -)
#undef FMA_
C_ void op_fsel(L<S, HW>& c, int t, int a, int b, int m, bool rc) {
    const bool take = c.single(a) ? c.s[a] >= 0.0f : c.f[a] >= 0.0;
    if (c.single(t) && c.single(b) && c.single(m)) c.s[t] = take ? c.s[m] : c.s[b]; else c.set0(t, take ? c.d0(m) : c.d0(b));
    fp_rc(c, rc);
}
C_ void op_fres(L<S, HW>& c, int t, int b, bool rc) { c.both(t, c.single(b) ? 1.0f / c.s[b] : float(1.0 / c.f[b])); fp_rc(c, rc); }
C_ void op_frsqrte(L<S, HW>& c, int t, int b, bool rc) { c.set0(t, 1.0 / std::sqrt(c.d0(b))); fp_rc(c, rc); }
C_ void op_fsqrts(L<S, HW>& c, int t, int b, bool rc) { c.both(t, float(std::sqrt(c.d0(b)))); fp_rc(c, rc); }
C_ void op_frsp(L<S, HW>& c, int t, int b, bool rc) { c.both(t, c.s0(b)); fp_rc(c, rc); }
C_ void convert(L<S, HW>& c, int t, int b, bool trunc, bool rc) {
    const double v = c.d0(b); double r = trunc ? v : std::nearbyint(v);
    const int32_t i = std::isnan(v) || r <= -2147483648.0 ? INT32_MIN : r >= 2147483647.0 ? INT32_MAX : int32_t(r);
    c.set0(t, f64(0xFFF8000000000000ull | uint32_t(i))); fp_rc(c, rc);
}
C_ void op_fctiw(L<S, HW>& c, int t, int b, bool rc) { convert(c, t, b, false, rc); }
C_ void op_fctiwz(L<S, HW>& c, int t, int b, bool rc) { convert(c, t, b, true, rc); }
template <class T, uint32_t S, bool HW> PPC_INLINE void compare(L<S, HW>& c, int f, T x, T y) { c.lt[f] = x < y; c.gt[f] = x > y; c.eq[f] = x == y; c.so[f] = __builtin_isunordered(x, y); }
C_ void op_fcmpu(L<S, HW>& c, int f, int a, int b) { if (c.single(a) && c.single(b)) compare(c, f, c.s[a], c.s[b]); else compare(c, f, c.d0(a), c.d0(b)); }
C_ void op_fcmpo(L<S, HW>& c, int f, int a, int b) { op_fcmpu(c, f, a, b); }
#define MOVE(nm, FN) C_ void op_##nm(L<S, HW>& c, int t, int b, bool rc) { if (c.single(t) && c.single(b)) c.s[t] = FN(c.s[b]); else c.set0(t, FN(c.d0(b))); fp_rc(c, rc); }
#define NEG_ABS(x) (-std::fabs(x))
MOVE(fmr, PPC_ID) MOVE(fneg, -) MOVE(fabs, std::fabs) MOVE(fnabs, NEG_ABS)
#undef MOVE
C_ void op_mffs(L<S, HW>& c, int t, bool rc) { c.set0(t, f64(0xFFF8000000000000ull | c.g.fpscr)); fp_rc(c, rc); }
C_ void op_mtfsf(L<S, HW>& c, int fm, int b, bool rc) {
    const uint32_t v = uint32_t(bits(c.d0(b)));
    for (int i = 0; i < 8; ++i) if (fm & (0x80 >> i)) c.g.fpscr = (c.g.fpscr & ~(0xFu << (28 - 4 * i))) | (v & (0xFu << (28 - 4 * i)));
    fp_rc(c, rc);
}
C_ void op_mtfsfi(L<S, HW>& c, int d, int imm, bool rc) { ppc::op_mtfsfi(c.g, d, imm, false); fp_rc(c, rc); }
C_ void op_mtfsb0(L<S, HW>& c, int b, bool rc) { ppc::op_mtfsb0(c.g, b, false); fp_rc(c, rc); }
C_ void op_mtfsb1(L<S, HW>& c, int b, bool rc) { ppc::op_mtfsb1(c.g, b, false); fp_rc(c, rc); }
C_ void op_mcrfs(L<S, HW>& c, int d, int s) { field(c, d, c.g.fpscr >> (28 - 4 * s)); c.g.fpscr &= ~(0xFu << (28 - 4 * s)); }

// ---- paired singles: 32-bit arithmetic on both halves (an operand kept as a double holds a rounded single here) ----
#define PS_BIN(nm, E0, E1) C_ void op_##nm(L<S, HW>& c, int t, int a, int b, bool rc) { const float a0 = c.s0(a), a1 = c.s1(a), b0 = c.s0(b), b1 = c.s1(b); (void)a0; (void)a1; (void)b0; (void)b1; c.pair(t, E0, E1); fp_rc(c, rc); }
PS_BIN(ps_add, a0 + b0, a1 + b1) PS_BIN(ps_sub, a0 - b0, a1 - b1) PS_BIN(ps_mul, a0 * b0, a1 * b1) PS_BIN(ps_div, a0 / b0, a1 / b1) PS_BIN(ps_muls0, a0 * b0, a1 * b0) PS_BIN(ps_muls1, a0 * b1, a1 * b1)
PS_BIN(ps_merge00, a0, b0) PS_BIN(ps_merge01, a0, b1) PS_BIN(ps_merge10, a1, b0) PS_BIN(ps_merge11, a1, b1)
#undef PS_BIN
C_ float pmadd(L<S, HW>& c, float x, float z, float y) { return madd(c, true, x, z, y, double(x), double(z), double(y)); }
#define PS_TRI(nm, E0, E1) C_ void op_##nm(L<S, HW>& c, int t, int a, int b, int m, bool rc) { const float a0 = c.s0(a), a1 = c.s1(a), b0 = c.s0(b), b1 = c.s1(b), c0 = c.s0(m), c1 = c.s1(m); (void)a0; (void)a1; (void)b0; (void)b1; (void)c0; (void)c1; c.pair(t, E0, E1); fp_rc(c, rc); }
PS_TRI(ps_madd, pmadd(c, a0, c0, b0), pmadd(c, a1, c1, b1)) PS_TRI(ps_msub, pmadd(c, a0, c0, -b0), pmadd(c, a1, c1, -b1))
PS_TRI(ps_nmadd, -pmadd(c, a0, c0, b0), -pmadd(c, a1, c1, b1)) PS_TRI(ps_nmsub, -pmadd(c, a0, c0, -b0), -pmadd(c, a1, c1, -b1))
PS_TRI(ps_madds0, pmadd(c, a0, c0, b0), pmadd(c, a1, c0, b1)) PS_TRI(ps_madds1, pmadd(c, a0, c1, b0), pmadd(c, a1, c1, b1))
PS_TRI(ps_sel, a0 >= 0.0f ? c0 : b0, a1 >= 0.0f ? c1 : b1) PS_TRI(ps_sum0, a0 + b1, c1) PS_TRI(ps_sum1, c0, a0 + b1)
#undef PS_TRI
#define PS_ONE(nm, E0, E1) C_ void op_##nm(L<S, HW>& c, int t, int b, bool rc) { const float b0 = c.s0(b), b1 = c.s1(b); c.pair(t, E0, E1); fp_rc(c, rc); }
PS_ONE(ps_res, 1.0f / b0, 1.0f / b1) PS_ONE(ps_rsqrte, float(1.0 / std::sqrt(double(b0))), float(1.0 / std::sqrt(double(b1)))) PS_ONE(ps_neg, -b0, -b1)
PS_ONE(ps_abs, std::fabs(b0), std::fabs(b1)) PS_ONE(ps_nabs, -std::fabs(b0), -std::fabs(b1)) PS_ONE(ps_mr, b0, b1)
#undef PS_ONE
C_ void op_ps_cmpu0(L<S, HW>& c, int f, int a, int b) { compare(c, f, c.s0(a), c.s0(b)); }
C_ void op_ps_cmpo0(L<S, HW>& c, int f, int a, int b) { compare(c, f, c.s0(a), c.s0(b)); }
C_ void op_ps_cmpu1(L<S, HW>& c, int f, int a, int b) { compare(c, f, c.s1(a), c.s1(b)); }
C_ void op_ps_cmpo1(L<S, HW>& c, int f, int a, int b) { compare(c, f, c.s1(a), c.s1(b)); }

// Quantized loads and stores. Compilers of the time use GQR0 for plain floats (the system sets it to 0 and nothing changes it), so index 0 needs no test; the others are looked up.
struct Pair { float a, b; };
__attribute__((noinline)) inline Pair quantized_load(Ctx& g, uint32_t e, int w, int i) {
    const uint32_t q = g.gqr[i]; const int type = (q >> 16) & 7, scale = ppc::gq_scale(q >> 24);
    const float a = float(ppc::gq_load1(g, e, type, scale)); return {a, w ? 1.0f : float(ppc::gq_load1(g, e + uint32_t(ppc::gq_bytes(type)), type, scale))};
}
__attribute__((noinline)) inline void quantized_store(Ctx& g, uint32_t e, int w, int i, float a, float b) {
    const uint32_t q = g.gqr[i]; const int type = q & 7, scale = ppc::gq_scale(q >> 8);
    ppc::gq_store1(g, e, type, scale, a); if (!w) ppc::gq_store1(g, e + uint32_t(ppc::gq_bytes(type)), type, scale, b);
}
C_ void psq_load(L<S, HW>& c, int t, uint32_t b, uint32_t e, int w, int i) {
    if (i != 0) { const Pair v = quantized_load(c.g, e, w, i); c.pair(t, v.a, v.b); return; }
    const float a = f32(rd32(c, b, e)); c.pair(t, a, w ? 1.0f : f32(rd32(c, b, e + 4)));
}
C_ void psq_store(L<S, HW>& c, int t, uint32_t b, uint32_t e, int w, int i, bool stack) {
    if (i != 0) { quantized_store(c.g, e, w, i, c.s0(t), w ? 0.0f : c.s1(t)); return; }
    if (!stack && !hardware(c, e)) note(e, w ? 3 : 7);
    wr32<1>(c, b, e, bits(c.s0(t))); if (!w) wr32<1>(c, b, e + 4, bits(c.s1(t)));
}
C_ void op_psq_l(L<S, HW>& c, int t, int a, int32_t d, int w, int i) { const uint32_t b = base(c, a); psq_load(c, t, b, b + uint32_t(d), w, i); }
C_ void op_psq_lu(L<S, HW>& c, int t, int a, int32_t d, int w, int i) { const uint32_t b = c.r[a], e = b + uint32_t(d); psq_load(c, t, b, e, w, i); c.r[a] = e; }
C_ void op_psq_lx(L<S, HW>& c, int t, int a, int b, int w, int i) { const uint32_t e = base(c, a) + c.r[b]; psq_load(c, t, e, e, w, i); }
C_ void op_psq_lux(L<S, HW>& c, int t, int a, int b, int w, int i) { const uint32_t e = c.r[a] + c.r[b]; psq_load(c, t, e, e, w, i); c.r[a] = e; }
C_ void op_psq_st(L<S, HW>& c, int t, int a, int32_t d, int w, int i) { const uint32_t b = base(c, a); psq_store(c, t, b, b + uint32_t(d), w, i, a == 1); }
C_ void op_psq_stu(L<S, HW>& c, int t, int a, int32_t d, int w, int i) { const uint32_t b = c.r[a], e = b + uint32_t(d); psq_store(c, t, b, e, w, i, a == 1); c.r[a] = e; }
C_ void op_psq_stx(L<S, HW>& c, int t, int a, int b, int w, int i) { const uint32_t e = base(c, a) + c.r[b]; psq_store(c, t, e, e, w, i, false); }
C_ void op_psq_stux(L<S, HW>& c, int t, int a, int b, int w, int i) { const uint32_t e = c.r[a] + c.r[b]; psq_store(c, t, e, e, w, i, false); c.r[a] = e; }
#undef C_
}  // namespace ppcv

// The moves the translator emits (l = the local copy, c = the context): I = in, O = out; r, f = ps0, p = ps1, c = CR field, t = CTR, x = carry.
#define Ir(i) l.r[i] = c.r[i];
#define Or(i) c.r[i] = l.r[i];
#ifdef UC_VITA_AUDIT
#define If(i) if (l.single(i) && double(float(c.f[i])) != c.f[i] && c.f[i] == c.f[i]) [[unlikely]] ppcv::audit_rounding(i); l.set0(i, c.f[i]);
#else
#define If(i) l.set0(i, c.f[i]);
#endif
#define Of(i) c.f[i] = l.d0(i);
#define Ip(i) l.set1(i, c.ps1[i]);
#define Op(i) c.ps1[i] = l.d1(i);
#define Ic(i) l.cr_in(i);
#define Oc(i) l.cr_out(i);
#define It(i) l.ctr = c.ctr;
#define Ot(i) c.ctr = l.ctr;
#define Ix(i) l.ca = c.xer_ca;
#define Ox(i) c.xer_ca = l.ca;
