#pragma once
#include "ppc_rt.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
#if defined(UC_VITA_CODE) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace uc {
using Fn = void (*)(ppc::Ctx&);
template<Fn Function> void invoke_hle(ppc::Ctx& c) {
#ifndef UC_VITA_NO_ROLLBACK
    // Only the checkpoint code needs to know which native calls are nested.
    struct Scope {
        ppc::Ctx& c;
        explicit Scope(ppc::Ctx& c):c(c) { ++c.native_depth; }
        ~Scope() { --c.native_depth; }
    } scope(c);
#endif
#ifdef UC_TRACE_MEM
    ::uc::mem_trace::hle(__PRETTY_FUNCTION__, c);   // "void uc::invoke_hle<&hle_Name>(ppc::Ctx &)": the HLE function's accesses are not traced
#endif
    Function(c);
}
// Native code that lowers a game function's prologue writes r14-r31 and f14-f31 of the context. Under UC_VITA_CODE no translated code puts them back, so one of
// these in its scope does; in the normal build the game's own epilogue has done it and this is nothing.
#ifdef UC_VITA_CODE
struct KeepPreserved {
    ppc::Ctx& c; uint32_t r[18]; double f[18], ps1[18];
    explicit KeepPreserved(ppc::Ctx& context) : c(context) { copy(r, c.r + 14, sizeof r); copy(f, c.f + 14, sizeof f); copy(ps1, c.ps1 + 14, sizeof ps1); }
    ~KeepPreserved() { copy(c.r + 14, r, sizeof r); copy(c.f + 14, f, sizeof f); copy(c.ps1 + 14, ps1, sizeof ps1); }
    // A multiple of 8 bytes. With NEON in place: a loop becomes a call of memcpy, which on a Vita is the system's, six of them for every indirect call.
    static inline __attribute__((always_inline)) void copy(void* to, const void* from, size_t size) {
#ifdef __ARM_NEON
        auto* t = static_cast<uint8_t*>(to); auto* a = static_cast<const uint8_t*>(from);
        for (; size >= 16; size -= 16, t += 16, a += 16) vst1q_u8(t, vld1q_u8(a));
        if (size) vst1_u8(t, vld1_u8(a));
#else
        std::memcpy(to, from, size);
#endif
    }
};
#else
struct KeepPreserved { explicit KeepPreserved(ppc::Ctx&) {} };
#endif
struct FnEntry { uint32_t addr; Fn fn; };

void dispatch_init(const FnEntry* table, size_t count, uint32_t text_begin, uint32_t text_end);
bool has_function(uint32_t addr);
std::vector<uint32_t> function_addresses();   // entry of every translated function, ascending
// Calls the translated function that starts exactly at `addr`; any other address is a fatal error that names the address.
void call_indirect(ppc::Ctx& c, uint32_t addr);
#ifdef UC_VITA_CODE
// The game code was translated with --target vita (runtime/ppc_vita.h): there a function leaves r14-r31 and f14-f31 of the context in any state. call_indirect, which native
// code uses, puts them back after the call; the translated code itself calls this one and does not need them.
void call_translated(ppc::Ctx& c, uint32_t addr);
#endif
void hle_sc(ppc::Ctx& c, uint32_t pc);
// Guest entry of the translated (or HLE) function containing host address `pc`; 0 outside generated code.
uint32_t guest_function_for_host(const void* pc);
}  // namespace uc
