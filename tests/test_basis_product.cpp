#include "check.h"
#include "ppc_fixture.h"
#include "hle/basis_product.h"
#include <random>

namespace {
using basis_product::neg;
using basis_product::one;

template<bool Joint> void test(ppc::Ctx& c) {
    // Use the words captured from the two actual callers, independent of the implementation.
    const uint32_t axis[] = {neg,neg,neg|one,0, neg,neg|one,neg,0, neg|one,neg,neg,0, neg,neg,neg,one};
    const uint32_t joint[] = {neg,neg,neg|one,neg, neg,neg|one,neg,neg, neg|one,neg,neg,neg, 0,0,0,one};
    c.r[1] = 0x80014000;
    c.r[3] = c.r[1] + 248;
    c.r[4] = c.r[1] + 120;
    auto* p = ppc::hp(c, c.r[1] - 320);
    for (int i = 0; i < 16; ++i) ppc::wr32(c, c.r[4] + 4*i, (Joint ? joint : axis)[i]);
    std::mt19937 random(0x80137bc4);
    for (int t = 0; t < 4096; ++t) {
        std::memset(p, 0xa5, 320);
        for (int i = 0; i < 16; ++i) {
            const auto sign = (t & (1 << (i % 4))) ? neg : 0u;
            const unsigned bits = t < 256 ? (t & (16 << (i % 4)) ? one : 0u) : random() % 0x7f000000;
            ppc::wr32(c, c.r[3] + 4*i, sign | (bits < 0x800000 ? 0u : bits));
        }
        for (int j = 0; j < 32; ++j) {
            c.f[j] = int32_t(random()) / 13.;
            c.ps1[j] = int32_t(random()) / 19.;
        }
        uint8_t before[640], after[640];
        std::memcpy(before, p, sizeof before);
        auto expected = c;
        hle_Leaf_80137BC4(expected);
        std::memcpy(after, p, sizeof after);
        std::memcpy(p, before, sizeof before);
        CHECK(basis_product::run<Joint>(c));
        CHECK(!std::memcmp(after, p, sizeof after));
        CHECK(!std::memcmp(c.f, expected.f, sizeof c.f));
        CHECK(!std::memcmp(c.ps1, expected.ps1, sizeof c.ps1));
        CHECK(!std::memcmp(c.r, expected.r, sizeof c.r));
        CHECK(c.lr == expected.lr && c.poll_count == expected.poll_count);
    }

    const auto reject = [&] {
        uint8_t bytes[640];
        std::memcpy(bytes, p, sizeof bytes);
        CHECK(!basis_product::run<Joint>(c));
        CHECK(!std::memcmp(bytes, p, sizeof bytes));
    };
    c.gqr[0] = 1;
    reject();
    c.gqr[0] = 0;
    for (auto bad : {1u,0x7f800000u,0xffc00000u}) {
        ppc::wr32(c, c.r[3] + 60, bad);
        reject();
    }
    ppc::wr32(c, c.r[3] + 60, one);
    ppc::wr32(c, c.r[4], 0);
    reject();
}
}

int main() {
    Fix f;
    test<false>(f.c);
    test<true>(f.c);
}
