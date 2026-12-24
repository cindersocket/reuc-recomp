#include "check.h"
#include "ppc_fixture.h"
#include "hle/tree_batch.h"
#include <algorithm>
#include <bit>
#include <cstring>
#include <random>

void hle_SegmentTriangleHit(ppc::Ctx&);
void hle_ClosestPointTriangle(ppc::Ctx&);
void hle_PSVECSubtract(ppc::Ctx&);
void hle_PSQUATDotProduct(ppc::Ctx&);

static void compare_tree(ppc::Ctx& c) {
    constexpr uint32_t query = 0x80041000, mesh = query + 128, vt = mesh + 128, node = vt + 64;
    constexpr uint32_t list = node + 128, tags = list + 128, vertices = tags + 128;
    constexpr uint32_t sp = 0x80049000;
    auto* scratch = ppc::hp(c, sp - 224);
    ppc::wr32(c, query, vt);
    ppc::wr32(c, vt + 16, 0x80125788);
    ppc::wr32(c, mesh + 24, tags);
    c.r[1] = sp;
    std::mt19937 random(0x80045bdc);
    auto fill = [&](uint32_t at, uint32_t size) {
        for (uint32_t i = 0; i < size; i += 4)
            ppc::wr32(c, at + i, std::bit_cast<uint32_t>(float(int(random() % 101) - 50) / 8));
    };
    uint32_t skipped = 0, hits = 0;
    for (unsigned trial = 0; trial < 16384; ++trial) {
        const auto count = 1u + uint32_t(random() % 32);
        fill(query + 8, 24);
        fill(vertices, 32*36);
        for (uint32_t i = 0; i < count; ++i) ppc::wr32(c, list + 4*i, random() % 32);
        c.poll_count = 0xfffff800u + trial % 2048;
        c.ps1[30] = 1.0 / 3;
        c.ps1[31] = -1.0 / 7;
        std::memset(scratch, int(trial & 255), 232);
        const auto before = c;
        const auto n = collision::tree_misses(c, query, mesh, node, list, vertices, count);
        CHECK(n < count && (c.poll_count & 2047u) + n < 2048);
        skipped += n;
        auto call = [&](uint32_t i) {
            auto id = ppc::rd32(c, list + 4*i);
            c.r[1] = sp - 80;
            c.r[3] = c.r[1] + 28;
            c.r[4] = query + 8;
            c.r[5] = query + 20;
            c.r[6] = vertices + 36*id;
            c.r[7] = c.r[27] = c.r[6] + 12;
            c.r[8] = c.r[28] = c.r[6] + 24;
            c.r[30] = id;
            c.lr = 0x801257d0;
            hle_SegmentTriangleHit(c);
            c.r[1] = sp;
        };
        c.poll_count += n;
        call(n);
        const auto after = c;
        uint8_t bytes[232];
        std::memcpy(bytes, scratch, sizeof bytes);
        c = before;
        std::memset(scratch, int(trial & 255), 232);
        for (uint32_t i = 0; i < n; ++i) {
            call(i);
            CHECK(!c.r[3]);
            ++c.poll_count;
        }
        call(n);
        hits += c.r[3];
        CHECK(!std::memcmp(bytes, scratch, sizeof bytes));
        CHECK(!std::memcmp(c.r, after.r, sizeof c.r));
        CHECK(!std::memcmp(c.ps1, after.ps1, sizeof c.ps1));
        CHECK(c.poll_count == after.poll_count);
    }
    CHECK(skipped > 40000 && hits > 100);
    std::printf("Tree queries compared %u skipped misses and %u final hits\n", skipped, hits);

    // With identical endpoints we can predict every miss. Make the final
    // triangle alias a prior stack write and require the whole run to fall back.
    std::memset(ppc::hp(c, query + 8), 0, 24);
    c.poll_count = 12;
    ppc::wr32(c, list, 0);
    ppc::wr32(c, list + 4, 1);
    auto run = [&](uint32_t v) { return collision::tree_misses(c, query, mesh, node, list, v, 2); };
    CHECK(run(vertices) == 1);
    CHECK(run(sp - 224 - 36) == 0);
    CHECK(run(sp - 224) == 0);
    c.gqr[0] = 1;
    CHECK(run(vertices) == 0);
    c.gqr[0] = 0;
    ppc::wr32(c, vt + 16, 0x80147C78);
    CHECK(run(vertices) == 0);
}

static void compare_bounds(ppc::Ctx& c, bool box) {
    constexpr uint32_t query = 0x80050000, mesh = query + 8192, vt = mesh + 128, node = vt + 64;
    constexpr uint32_t list = node + 128, tags = list + 128, vertices = tags + 128, sp = 0x80059000;
    const uint32_t depth = box ? 1440 : 704, frame = sp - depth, flag = box ? 4 : 2;
    const auto radius = query + (box ? 68 : 20);
    auto* scratch = ppc::hp(c, frame);
    c.r[1] = sp;
    auto number = [&](uint32_t at, float f) { ppc::wr32(c, at, std::bit_cast<uint32_t>(f)); };
    ppc::wr32(c, query, vt);
    ppc::wr32(c, vt + 16, box ? 0x80147C78 : 0x80124BEC);
    ppc::wr32(c, mesh + 24, tags);
    number(c.r[2] - 26264, 0);
    number(c.r[2] - 26260, 1);
    std::mt19937 random(0x80197ac8);
    uint32_t skipped = 0, contacts = 0, covered = 0;
    auto scan = [&](uint32_t n, collision::TreeCheck* check = nullptr) {
        return collision::tree_misses(c, query, mesh, node, list, vertices, n, flag, check);
    };
    for (unsigned trial = 0; trial < 8192; ++trial) {
        uint32_t count = 2 + random() % 31;
        auto fill = [&](uint32_t at, uint32_t size) {
            for (uint32_t i = 0; i < size; i += 4)
                number(at + i, float(int(random() % 129) - 64) / 8);
        };
        fill(query + 8, 12);
        fill(vertices, 32*36);
        for (uint32_t i = 0; i < count; ++i) ppc::wr32(c, list + 4*i, random() % 32);
        const float r = float(random() % 32) / 8;
        number(radius, r);
        c.poll_count = 0xfffff800u + trial % 2048;
        const auto before = c;
        std::memset(scratch, int(trial & 255), depth + 8);
        collision::TreeCheck check;
        const auto n = scan(count, &check);
        CHECK(n < count && (c.poll_count & 2047u) + n < 2048);
        for (uint32_t j = 0; j < depth + 8; ++j) CHECK(scratch[j] == (trial & 255));
        CHECK(scan(count) == n);
        if (n) {
            CHECK(check.address == frame + 8 && check.size == 48 && check.radius2 == r*r);
            CHECK(!std::memcmp(check.expected, scratch + 8, 48));
        }
        skipped += n;
        auto call = [&](uint32_t i) {
            const auto a = vertices + 36*ppc::rd32(c, list + 4*i);
            const auto out = frame + 224 + 20, delta = frame + 224 + 8;
            const auto region = frame + 224 + 64 + (box ? 8 : 20);
            c.r[1] = frame + 224;
            c.r[3] = out;
            c.r[4] = query + 8;
            c.r[5] = a;
            c.r[6] = a + 12;
            c.r[7] = a + 24;
            c.r[8] = region;
            c.lr = 0x80197af8;
            hle_ClosestPointTriangle(c);
            covered |= 1u << ppc::rd32(c, region);
            c.r[3] = out;
            c.r[4] = query + 8;
            c.r[5] = delta;
            hle_PSVECSubtract(c);
            c.r[3] = c.r[4] = delta;
            hle_PSQUATDotProduct(c);
            c.r[1] = sp;
            return c.f[1] > r*r;
        };
        c.poll_count += n;
        const bool miss = call(n);
        const auto after = c;
        uint8_t bytes[1448];
        std::memcpy(bytes, scratch, depth + 8);
        c = before;
        std::memset(scratch, int(trial & 255), depth + 8);
        for (uint32_t i = 0; i < n; ++i) {
            CHECK(call(i));
            ++c.poll_count;
        }
        CHECK(miss == call(n));
        contacts += !miss;
        CHECK(!std::memcmp(bytes, scratch, depth + 8));
        CHECK(!std::memcmp(c.r, after.r, sizeof c.r));
        CHECK(!std::memcmp(c.f, after.f, sizeof c.f));
        CHECK(!std::memcmp(c.ps1, after.ps1, sizeof c.ps1));
        CHECK(c.poll_count == after.poll_count && c.lr == after.lr);
    }
    CHECK(skipped > 20000 && contacts > 100 && covered == 127);
    std::printf("%s bounds compared %u skipped misses and %u possible hits\n", box ? "Box" : "Sphere", skipped, contacts);
    // Exact tangency must stay on the original path, even for a degenerate triangle.
    std::memset(ppc::hp(c, vertices), 0, 72);
    std::memset(ppc::hp(c, query + 8), 0, 12);
    number(query + 8, 1);
    number(radius, 1);
    ppc::wr32(c, list, 0);
    ppc::wr32(c, list + 4, 1);
    c.poll_count = 1;
    CHECK(!scan(2));
    number(radius, 0);
    CHECK(scan(2) == 1);
    CHECK(!collision::tree_misses(c, query, mesh, node, list, vertices, 2, 1));
    CHECK(!collision::tree_misses(c, query, mesh, node, list, frame - 36, 2, flag));
    CHECK(!collision::tree_misses(c, query, mesh, node, frame, vertices, 2, flag));
    if (!box) {
        *ppc::hp(c, query + 4124) = 1;
        CHECK(!scan(2));
        *ppc::hp(c, query + 4124) = 0;
    }
    c.poll_count = 2047;
    CHECK(!scan(2));
}

int main() {
    Fix fix;
    auto& c = fix.c;
    c.r[2] = 0x80038000;
    ppc::wr32(c, c.r[2] - 32296, std::bit_cast<uint32_t>(1e-4f));
    ppc::wr32(c, c.r[2] - 32304, 0);
    ppc::wr32(c, c.r[2] - 32300, std::bit_cast<uint32_t>(1.0f));
    compare_tree(c);
    compare_bounds(c, false);
    compare_bounds(c, true);
}
