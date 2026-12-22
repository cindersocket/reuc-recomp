// The Vita mode of the translator (runtime/ppc_vita.h, common/translator/emit_vita.cpp) against the normal one: random functions, the same registers and memory, the same
// results. The functions come from tools/vitacheck_gen; the root functions store every register at the end, so comparing memory compares everything.
#include "check.h"
#include "guest_mem.h"
#include "ppc_rt.h"
#include <cmath>
#include <csignal>
#include <unistd.h>
#include <cstring>
#include <memory>
#include <random>
#include <vector>

struct VitaCheck { uint32_t address; void (*normal)(ppc::Ctx&); void (*vita)(ppc::Ctx&); };
extern const VitaCheck vita_checks[];
extern const size_t vita_check_count;

namespace {
constexpr uint32_t kData = 0x80400000u, kSize = 0x8000, kStack = 0x80600000u;
char where[80];   // for the crash handler
void crashed(int) { (void)!write(2, where, std::strlen(where)); _exit(3); }
void note(const char* which, size_t k, int round) { std::snprintf(where, sizeof where, "crash in function %08X round %d: %s translation\n", vita_checks[k].address, round, which); }
uint32_t word_at(const std::vector<uint8_t>& m, size_t i) { uint32_t v; std::memcpy(&v, m.data() + i, 4); return _byteswap_ulong(v); }
bool nan32(uint32_t v) { return (v & 0x7FFFFFFFu) > 0x7F800000u; }
}

int main() {
    uc::guest_mem_init();
    std::signal(SIGBUS, crashed); std::signal(SIGSEGV, crashed);
    auto start = std::make_unique<ppc::Ctx>(); auto c = std::make_unique<ppc::Ctx>();
    start->mem = uc::guest_mem_base();
    uint8_t* const data = start->mem + kData;
    std::mt19937 rng(7);
    size_t bad = 0;
    for (size_t k = 0; k < vita_check_count; ++k) {
        bool reported = false;
        for (int round = 0; round < 50; ++round) {
            for (auto& r : start->r) r = rng() % 4 ? rng() : rng() % 64;
            for (int i = 0; i < 32; ++i) {
                const auto value = [&] { return double(float(int(rng() % 4001) - 2000) / 64.0f); };
                start->f[i] = value(); start->ps1[i] = value();
            }
            for (auto& f : start->cr) f = uint8_t(1u << (1 + rng() % 3));
            start->xer_ca = rng() & 1; start->ctr = rng() % 100;
            start->r[1] = kStack; start->r[13] = kData + 0x7000; start->r[27] = 8 * (rng() % 40); start->r[28] = kData + 0x1000; start->r[29] = kData + 0x1400;
            std::vector<uint8_t> before(kSize), normal(kSize), vita(kSize);
            for (size_t i = 0; i < kSize; i += 4) { const float f = float(int(rng() % 4001) - 2000) / 32.0f; uint32_t v; std::memcpy(&v, &f, 4); v = _byteswap_ulong(v); std::memcpy(before.data() + i, &v, 4); }
            std::memcpy(data, before.data(), kSize); *c = *start; note("normal", k, round); vita_checks[k].normal(*c); std::memcpy(normal.data(), data, kSize);
            std::memcpy(data, before.data(), kSize); *c = *start; note("vita", k, round); vita_checks[k].vita(*c); std::memcpy(vita.data(), data, kSize);
            for (size_t i = 0; i < kSize; i += 4) {
                const uint32_t x = word_at(normal, i), y = word_at(vita, i);
                if (x == y || (nan32(x) && nan32(y))) continue;   // the sign and payload of a NaN are not defined
                ++bad;
                if (!reported) std::fprintf(stderr, "function %08X round %d: data+%04zX is %08X, the normal translation gives %08X\n", vita_checks[k].address, round, i, y, x);
                reported = true;
                break;
            }
        }
    }
    if (bad) std::fprintf(stderr, "%zu of %zu runs differ\n", bad, vita_check_count * 50);
    CHECK(bad == 0);
    std::printf("test_ppc_vita: %zu functions\n", vita_check_count);
    return 0;
}
