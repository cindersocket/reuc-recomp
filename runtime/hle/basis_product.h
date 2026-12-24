#pragma once
#include "gx_write_watch.h"
#include "ppc_rt.h"
#include <array>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>

void hle_Leaf_80137BC4(ppc::Ctx&);

namespace basis_product {
constexpr uint32_t neg = 0x80000000u;
constexpr uint32_t one = 0x3f800000u;

// The two constructors differ in the signs of their zero coefficients.
template<bool Joint> constexpr auto right_words() {
    constexpr uint32_t column = Joint ? neg : 0, row = Joint ? 0 : neg;
    std::array<uint32_t, 16> words{
        neg, neg, neg|one, column, neg, neg|one, neg, column,
        neg|one, neg, neg, column, row, row, row, one
    };
    for (auto& word : words) word = __builtin_bswap32(word);
    return words;
}

inline void store64(uint8_t* p, double value) {
    uint64_t v = __builtin_bswap64(std::bit_cast<uint64_t>(value));
    std::memcpy(p, &v, 8);
}
inline void store32(uint8_t* p, uint32_t value) {
    value = __builtin_bswap32(value);
    std::memcpy(p, &value, 4);
}

// Under round-to-nearest a zero sum is negative only if every term is
// negative zero. A plain sign flip gives the wrong answer for axis-aligned bones.
inline uint32_t signed_word(uint32_t v, uint32_t zero_sign) {
    return (v & ~neg) ? v : zero_sign;
}

// Only called on the non-overlapping scratch matrices in AxisMatrix and
// JointBasis. Both callers already validated all three guest ranges.
template<bool Joint> inline bool run(ppc::Ctx& c) {
    if (uc::rollback_memory_base || c.gqr[0]) return false;
    auto* left = ppc::hp(c, c.r[3]);
    const auto* right = ppc::hp(c, c.r[4]);
    constexpr auto expected = right_words<Joint>();
    if (std::memcmp(right, expected.data(), 64)) return false;
    uint32_t a[16], out[16];
    std::memcpy(a, left, 64);
    for (auto& w : a) {
        w = __builtin_bswap32(w);
        const auto m = w & ~neg;
        if (m >= 0x7f800000 || (m && m < 0x800000)) return false;
    }
    constexpr auto last_column = Joint ? neg : 0u;
    constexpr auto last_row = Joint ? 0u : neg;
    for (int i = 0; i < 16; i += 4) {
        const auto x = a[i], y = a[i+1], z = a[i+2], w = a[i+3];
        const auto xyz = ~(x | y | z) & (w ^ last_row) & neg;
        const auto fourth = (x ^ last_column) & (y ^ last_column) & (z ^ last_column) & w & neg;
        out[i]   = signed_word(z ^ neg, xyz);
        out[i+1] = signed_word(y ^ neg, xyz);
        out[i+2] = signed_word(x ^ neg, xyz);
        out[i+3] = signed_word(w, fourth);
    }

    auto* stack = ppc::hp(c, c.r[1] - 320);
    gx::note_write_range(c.r[3], 64);
    store32(stack, c.r[1]);
    store32(stack + 8, out[1]);
    store64(stack + 16, std::bit_cast<float>((a[9] ^ last_column) & neg));
    store64(stack + 24, std::bit_cast<float>((a[13] ^ neg) & neg));
    // A later guest call can observe the floating-point save area.
    for (int j = 14; j < 32; ++j) {
        auto* p = stack + (j - 12) * 16;
        store64(p, c.f[j]);
        store32(p + 8, std::bit_cast<uint32_t>(float(c.f[j])));
        const auto paired = float(c.ps1[j]);
        store32(p + 12, std::bit_cast<uint32_t>(paired));
        c.ps1[j] = paired;
    }
    // The last three partial dot products are still live in the original.
    const auto f8 = (a[8] ^ last_column) & (a[9] ^ last_column) & (a[10] ^ last_column) & neg;
    const auto f9 = signed_word(a[8] ^ neg, ~(a[8] | a[9] | a[10]) & neg);
    const auto f12 = signed_word(a[12] ^ neg, ~(a[12] | a[13]) & neg);
    const uint32_t fp[] = {out[15],out[14],out[13],out[11],out[12],out[9],one,out[10],
                           f8,f9,last_row,neg,f12,a[15]};
    for (int j = 0; j < 14; ++j) c.f[j] = c.ps1[j] = std::bit_cast<float>(fp[j]);
    for (auto& w : out) w = __builtin_bswap32(w);
    std::memcpy(left, out, 64);
    return true;
}

inline int mode() {
    static const int setting = [] {
        auto* s = std::getenv("UC_VITA_BASIS_PRODUCT");
        if (std::getenv("UC_LEAF_OFF") || std::getenv("UC_LEAF_VERIFY")) return 0;
        return s ? std::atoi(s) : 1;
    }();
    return setting;
}

// Only the diagnostic path runs both versions. Keep its stack out of the hot path.
template<bool Joint> [[gnu::noinline]] void verify(ppc::Ctx& c) {
    auto* left = ppc::hp(c, c.r[3]);
    auto* stack = ppc::hp(c, c.r[1] - 320);
    uint8_t before[64], scratch[320], product[64], written[320];
    double paired[18], fp[32], ps[32];
    std::memcpy(before, left, 64);
    std::memcpy(scratch, stack, 320);
    std::memcpy(paired, c.ps1 + 14, sizeof paired);
    if (!run<Joint>(c)) {
        hle_Leaf_80137BC4(c);
        return;
    }
    std::memcpy(product, left, 64);
    std::memcpy(written, stack, 320);
    std::memcpy(fp, c.f, sizeof fp);
    std::memcpy(ps, c.ps1, sizeof ps);
    std::memcpy(left, before, 64);
    std::memcpy(stack, scratch, 320);
    std::memcpy(c.ps1 + 14, paired, sizeof paired);
    hle_Leaf_80137BC4(c);
    if (std::memcmp(left, product, 64) || std::memcmp(stack, written, 320) ||
        std::memcmp(c.f, fp, sizeof fp) || std::memcmp(c.ps1, ps, sizeof ps)) {
        std::fprintf(stderr, "[basis-product] mismatch lr=%08X\n", c.lr);
        std::fflush(stderr);
        std::abort();
    }
    static std::atomic<unsigned> total;
    const auto count = ++total;
    if (count == 1 || count % 10000 == 0)
        std::fprintf(stderr, "[basis-product] %s verified %u\n", Joint ? "joint" : "axis", count);
}

template<bool Joint> inline void multiply(ppc::Ctx& c) {
    const int setting = mode();
    if (setting == 1 && run<Joint>(c)) return;
    if (setting == 2) return verify<Joint>(c);
    hle_Leaf_80137BC4(c);
}
} // namespace basis_product
