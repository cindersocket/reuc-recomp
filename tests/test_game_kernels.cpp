#include "check.h"
#include "ppc_fixture.h"
#include "gx_write_watch.h"
#include <array>
#include <bit>
#include <random>
#include <cstring>

using ppc::Ctx;
void hle_SegmentTriangleHit(Ctx&);
void hle_Leaf_8003EDD0(Ctx&);
void hle_PSMTXIdentity(Ctx&);
void hle_PSMTXCopy(Ctx&);
void hle_PSMTXScaleApply(Ctx&);
void hle_PSMTXTransApply(Ctx&);
void hle_PSMTXConcat(Ctx&);

static void matrix_writes(Ctx& c) {
    // Unaligned, overlapping copies must still read one pair immediately before its store.
    constexpr uint32_t base = 0xE0000FA0;
    std::array<uint8_t,192> bytes;
    uint8_t* ptr = ppc::hp(c,base);
    c.gqr[0] = 0;
    for (int delta = -48; delta <= 48; ++delta) {
        for (unsigned i = 0; i < bytes.size(); ++i) bytes[i] = uint8_t(i);
        std::memcpy(ptr,bytes.data(),bytes.size());
        c.r[3] = base + 72;
        c.r[4] = c.r[3] + delta;
        for (int i = 72; i < 120; i += 8)
            std::memmove(bytes.data()+i+delta,bytes.data()+i,8);
        hle_PSMTXCopy(c);
        CHECK(!std::memcmp(ptr,bytes.data(),bytes.size()));
    }
    c.r[2] = 0x80020000;
    c.f[1] = c.f[2] = c.f[3] = 1.0;
    uc::rollback_memory_base = c.mem;
    for (auto fn : {hle_PSMTXIdentity,hle_PSMTXCopy,hle_PSMTXTransApply,hle_PSMTXScaleApply,hle_PSMTXConcat}) {
        for (unsigned offset = 0; offset <= 48; ++offset) {
            const uint32_t dst = 0xE0001000 - offset;
            const unsigned first = (dst & 0x3FFFFFFF) >> 12, last = ((dst+47) & 0x3FFFFFFF) >> 12;
            for (unsigned page = first-1; page <= last+1; ++page) uc::rollback_dirty[page] = 0;
            const auto stamp = gx::watch_stamp();
            c.r[3] = fn == hle_PSMTXIdentity ? dst : 0x80020000;
            c.r[4] = fn == hle_PSMTXConcat ? 0x90020000 : dst;
            c.r[5] = dst;
            fn(c);
            for (unsigned page = first-1; page <= last+1; ++page) {
                const bool touched = first <= page && page <= last;
                CHECK(gx::written_since(page << 12,1,stamp) == touched);
                CHECK(bool(uc::rollback_dirty[page]) == touched);
            }
        }
    }
    uc::rollback_memory_base = {};
}

static void object_mask(Ctx& c) {
    constexpr uint32_t object = 0x80020100;
    std::mt19937 rng(0x8003EDD0);
    for (unsigned bit = 0; bit < 32; ++bit) {
        for (unsigned phase = 0; phase < 2048; ++phase) {
            const uint32_t flag = 1u << bit;
            const uint32_t query = (uint32_t(rng()) | 1u) << bit;
            uint32_t mask = rng();
            if (mask == query) mask = ~mask;
            for (auto& r : c.r) r = rng();
            c.r[3] = object;
            c.r[4] = query;
            c.xer_so = phase & 1;
            c.poll_count = phase;
            ppc::wr32(c,object + 4,mask);
            Ctx expected = c;
            expected.r[5] = flag;
            expected.r[6] = mask & 0xFFFF0000u;
            expected.r[7] = bit;
            expected.r[3] = (expected.r[6] & flag) != 0;
            expected.r[0] = (0u - (expected.r[6] & flag)) | (expected.r[6] & flag);
            expected.poll_count += bit;
            ppc::cr0(expected,flag);
            hle_Leaf_8003EDD0(c);
            CHECK(!std::memcmp(c.r,expected.r,sizeof(c.r)));
            CHECK(c.cr[0] == expected.cr[0] && c.poll_count == expected.poll_count);
        }
    }
}

// The endpoint is just above the triangle but the rounded parameter is one.
// A strict bounding-box rejection would incorrectly discard this contact.
static void endpoint(Ctx& c) {
    constexpr float points[] = {
        511.22161865f,1.599999905f,4.84972143f, 511.22161865f,-0.499999762f,4.84972143f,
        464.5882263f,-0.5f,18.2587471f, 614.02356f,-0.5f,-18.2587471f,
        464.5882263f,-0.5f,-18.2587471f
    };
    c.r[1] = 0x80020000;
    c.r[2] = 0x80040000;
    c.lr = 0x801257D0;
    ppc::wr32(c,c.r[2]-32296,std::bit_cast<uint32_t>(0.000001f));
    ppc::wr32(c,c.r[2]-32304,0);
    ppc::wr32(c,c.r[2]-32300,0x3F800000);
    for (unsigned i = 0; i < 6; ++i) c.r[3+i] = 0x80050000+12*i;
    for (unsigned i = 0; i < 15; ++i) ppc::wr32(c,c.r[4]+4*i,std::bit_cast<uint32_t>(points[i]));
    hle_SegmentTriangleHit(c);
    CHECK(c.r[3] == 1);
}
int main() {
    Fix fixture;
    matrix_writes(fixture.c);
    object_mask(fixture.c);
    endpoint(fixture.c);
}
