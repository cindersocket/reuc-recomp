#include "guest_mem.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

// UC_COMPACT_MEMORY (runtime/guest_base.h): the three RAM blocks once each, reached at every address the console mirrors them to through the table.
#ifdef UC_VITA_MEMORY
// The blocks at fixed places, and a table by the top 8 address bits, for the code of the translator's Vita mode (runtime/ppc_vita.h).
// It is looked up with a pointer that can lie just outside the block its offset leads into (a loop that starts 4 bytes before an array), so each block also has the entries next to it.
#ifdef __arm__
#define HOST(block) uintptr_t(block)
#else
static uintptr_t host_address(const uint8_t* p) { __asm__("" : "+r"(p)); return uintptr_t(p); }   // at run time: a Mach-O fixup cannot hold an address this far outside its block
#define HOST(block) host_address(block)
#endif
extern "C" {
alignas(4096) uint8_t uc_mem1[0x01800000], uc_mem2[0x04000000], uc_locked_cache[0x00010000];
#define MEM1_AT(i) ((i) <= 0x02 || (i) == 0x7F || ((i) >= 0x80 && (i) <= 0x82) || (i) == 0xBF || ((i) >= 0xC0 && (i) <= 0xC2))
#define DELTA(i) (MEM1_AT(i) ? HOST(uc_mem1) - ((i) <= 0x02 ? uintptr_t(0) : (i) <= 0x82 ? uintptr_t(0x80000000u) : uintptr_t(0xC0000000u)) : \
    (i) >= 0x0F && (i) <= 0x14 ? HOST(uc_mem2) - uintptr_t(0x10000000u) : (i) >= 0x8F && (i) <= 0x94 ? HOST(uc_mem2) - uintptr_t(0x90000000u) : (i) >= 0xCF && (i) <= 0xD4 ? HOST(uc_mem2) - uintptr_t(0xD0000000u) : \
    (i) >= 0x1F && (i) <= 0x21 ? HOST(uc_locked_cache) - uintptr_t(0x20000000u) : (i) >= 0xDF && (i) <= 0xE1 ? HOST(uc_locked_cache) - uintptr_t(0xE0000000u) : \
    uintptr_t(0) - (uintptr_t((i) & 0xF0) << 24))   // no such memory: a host address below 256 MB, which faults
#define ROW4(i) DELTA(i), DELTA((i) + 1), DELTA((i) + 2), DELTA((i) + 3)
#define ROW16(i) ROW4(i), ROW4((i) + 4), ROW4((i) + 8), ROW4((i) + 12)
#define ROW64(i) ROW16(i), ROW16((i) + 16), ROW16((i) + 32), ROW16((i) + 48)
extern const uintptr_t uc_guest_delta[256];
const uintptr_t uc_guest_delta[256] = {ROW64(0), ROW64(64), ROW64(128), ROW64(192)};
}
#endif

namespace uc {
namespace {
GuestBase g_base;
#ifndef UC_VITA_MEMORY
constexpr size_t kAlign = 4096;
uint8_t* block(const char* what, size_t size) {
    void* memory = aligned_alloc(kAlign, size);
    if (!memory) { std::fprintf(stderr, "fatal: cannot allocate guest memory (%s, %zu bytes)\n", what, size); std::exit(4); }
    return static_cast<uint8_t*>(std::memset(memory, 0, size));
}
#endif
}
void guest_mem_init() {
    if (g_base) return;
#ifdef UC_VITA_MEMORY
    const uintptr_t mem1 = uintptr_t(uc_mem1), mem2 = uintptr_t(uc_mem2), cache = uintptr_t(uc_locked_cache);
#else
    const uintptr_t mem1 = uintptr_t(block("MEM1", 0x01800000)), mem2 = uintptr_t(block("MEM2", 0x04000000)), cache = uintptr_t(block("locked cache", 0x00010000));
#endif
    GuestBase base{};
    for (uint32_t i = 0; i < 16; ++i) base.delta[i] = uintptr_t(0) - (uintptr_t(i) << 28);   // unmapped: host addresses below 256 MB
    for (uint32_t i : {0x0u, 0x8u, 0xCu}) base.delta[i] += mem1;
    for (uint32_t i : {0x1u, 0x9u, 0xDu}) base.delta[i] += mem2;
    for (uint32_t i : {0x2u, 0xEu}) base.delta[i] += cache;
    g_base = base;
}
GuestBase guest_mem_base() { return g_base; }
}
