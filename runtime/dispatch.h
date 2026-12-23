#pragma once
#include "ppc_rt.h"
#include <cstddef>
#include <cstdint>
#include <vector>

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
    explicit KeepPreserved(ppc::Ctx& context) : c(context) { for (int i = 0; i < 18; ++i) { r[i] = c.r[14 + i]; f[i] = c.f[14 + i]; ps1[i] = c.ps1[14 + i]; } }
    ~KeepPreserved() { for (int i = 0; i < 18; ++i) { c.r[14 + i] = r[i]; c.f[14 + i] = f[i]; c.ps1[14 + i] = ps1[i]; } }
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
