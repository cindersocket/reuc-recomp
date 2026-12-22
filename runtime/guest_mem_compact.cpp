#include "guest_mem.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

// UC_COMPACT_MEMORY (runtime/guest_base.h): the three RAM blocks once each, reached at every address the console mirrors them to through the table.
namespace uc {
namespace {
GuestBase g_base;
constexpr size_t kAlign = 4096;
uint8_t* block(const char* what, size_t size) {
    void* memory = aligned_alloc(kAlign, size);
    if (!memory) { std::fprintf(stderr, "fatal: cannot allocate guest memory (%s, %zu bytes)\n", what, size); std::exit(4); }
    return static_cast<uint8_t*>(std::memset(memory, 0, size));
}
}
void guest_mem_init() {
    if (g_base) return;
    const uintptr_t mem1 = uintptr_t(block("MEM1", 0x01800000)), mem2 = uintptr_t(block("MEM2", 0x04000000)), cache = uintptr_t(block("locked cache", 0x00010000));
    GuestBase base{};
    for (uint32_t i = 0; i < 16; ++i) base.delta[i] = uintptr_t(0) - (uintptr_t(i) << 28);   // unmapped: host addresses below 256 MB
    for (uint32_t i : {0x0u, 0x8u, 0xCu}) base.delta[i] += mem1;
    for (uint32_t i : {0x1u, 0x9u, 0xDu}) base.delta[i] += mem2;
    for (uint32_t i : {0x2u, 0xEu}) base.delta[i] += cache;
    g_base = base;
}
GuestBase guest_mem_base() { return g_base; }
}
