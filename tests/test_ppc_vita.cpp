// The Vita mode of the translator (runtime/ppc_vita.h, common/translator/emit_vita.cpp) against the normal one: random functions, the same registers and memory, the same
// results. The functions come from tools/vitacheck_gen; the root functions store every register at the end, so comparing memory compares everything.
#include "check.h"
#include "dispatch.h"
#include "guest_mem.h"
#include "ppc_rt.h"
#include <cmath>
#include <csignal>
#include <unistd.h>
#include <cstring>
#include <memory>
#include <random>
#include <vector>

struct VitaCheck { uint32_t address; void (*normal)(ppc::Ctx&); void (*vita)(ppc::Ctx&); const char* shape; };
extern const VitaCheck vita_checks[];
extern const size_t vita_check_count;
struct VitaTable { const uc::FnEntry* functions; size_t count; uint32_t begin, end; };
extern const VitaTable vita_tables[];   // the normal translation's functions and the Vita one's
extern const uint32_t vita_pointers[];  // the function pointers the program loads from r13 + 0x100
extern const size_t vita_pointer_count;

namespace {
constexpr uint32_t kData = 0x80400000u, kSize = 0x8000, kStack = 0x80600000u;
char where[160];   // for the crash handler
void crashed(int) { (void)!write(2, where, std::strlen(where)); _exit(3); }
void note(const char* which, size_t k, int round) { std::snprintf(where, sizeof where, "crash in function %08X (%s) round %d: %s translation\n", vita_checks[k].address, vita_checks[k].shape, round, which); }
uint32_t word_at(const std::vector<uint8_t>& m, size_t i) { uint32_t v; std::memcpy(&v, m.data() + i, 4); return _byteswap_ulong(v); }
bool nan32(uint32_t v) { return (v & 0x7FFFFFFFu) > 0x7F800000u; }
}

int main() {
    uc::guest_mem_init();
    std::signal(SIGBUS, crashed); std::signal(SIGSEGV, crashed);
    auto c = std::make_unique<ppc::Ctx>();
    uint8_t* const mem = uc::guest_mem_base();
    uint8_t* const data = mem + kData;
    constexpr int kRounds = 50;
    std::mt19937 rng(7);
    size_t bad = 0;
    std::vector<bool> reported(vita_check_count);
    std::vector<ppc::Ctx> start(vita_check_count);
    std::vector<std::vector<uint8_t>> before(vita_check_count, std::vector<uint8_t>(kSize)), normal = before;
    for (int round = 0; round < kRounds; ++round) {
        for (size_t k = 0; k < vita_check_count; ++k) {
            ppc::Ctx& s = start[k];
            s.mem = mem;
            for (auto& r : s.r) r = rng() % 4 ? rng() : rng() % 64;
            for (int i = 0; i < 32; ++i) {
                const auto value = [&] { return double(float(int(rng() % 4001) - 2000) / 64.0f); };
                s.f[i] = value(); s.ps1[i] = value();
            }
            s.gqr[1] = 0; s.gqr[2] = 0x04070407u;   // signed 16-bit, scale 4, both ways; no other program uses a GQR
            for (auto& f : s.cr) f = uint8_t(1u << (1 + rng() % 3));
            s.xer_ca = rng() & 1; s.ctr = rng() % 100;
            s.r[1] = kStack; s.r[13] = kData + 0x7000; s.r[27] = 8 * (rng() % 40); s.r[28] = kData + 0x1000; s.r[29] = kData + 0x1400;
            for (size_t i = 0; i < kSize; i += 4) { const float f = float(int(rng() % 4001) - 2000) / 32.0f; uint32_t v; std::memcpy(&v, &f, 4); v = _byteswap_ulong(v); std::memcpy(before[k].data() + i, &v, 4); }
            for (size_t i = 0; i < vita_pointer_count; ++i) { const uint32_t v = _byteswap_ulong(vita_pointers[i]); std::memcpy(before[k].data() + 0x7100 + 4 * i, &v, 4); }
        }
        for (int mode = 0; mode < 2; ++mode) {   // pointers lead to the functions of the translation that runs
            const VitaTable& t = vita_tables[mode];
            uc::dispatch_init(t.functions, t.count, t.begin, t.end);
            for (size_t k = 0; k < vita_check_count; ++k) {
                std::memcpy(data, before[k].data(), kSize); *c = start[k]; note(mode ? "vita" : "normal", k, round);
                (mode ? vita_checks[k].vita : vita_checks[k].normal)(*c);
                if (!mode) { std::memcpy(normal[k].data(), data, kSize); continue; }
                const std::vector<uint8_t> vita(data, data + kSize);
                for (size_t i = 0; i < kSize; i += 4) {
                    const uint32_t x = word_at(normal[k], i), y = word_at(vita, i);
                    if (x == y || (nan32(x) && nan32(y))) continue;   // the sign and payload of a NaN are not defined
                    ++bad;
                    if (!reported[k]) std::fprintf(stderr, "function %08X (%s) round %d: data+%04zX is %08X, the normal translation gives %08X\n", vita_checks[k].address, vita_checks[k].shape, round, i, y, x);
                    reported[k] = true;
                    break;
                }
            }
        }
    }
    if (bad) std::fprintf(stderr, "%zu of %zu runs differ\n", bad, vita_check_count * kRounds);
    CHECK(bad == 0);
    std::printf("test_ppc_vita: %zu functions\n", vita_check_count);
    return 0;
}
