#include "dispatch.h"
#include <algorithm>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <utility>
#include <vector>

namespace uc {
static std::vector<Fn> g_dense;
static uint32_t g_begin, g_bytes;
static std::vector<std::pair<uintptr_t, uint32_t>> g_by_host; // host entry -> guest entry, sorted

void dispatch_init(const FnEntry* table, size_t count, uint32_t text_begin, uint32_t text_end) {
    g_begin = text_begin;
    g_bytes = text_end - text_begin;
    g_dense.assign(g_bytes / 4, nullptr);
    for (size_t i = 0; i < count; ++i) g_dense[(table[i].addr - text_begin) / 4] = table[i].fn;
    g_by_host.clear(); g_by_host.reserve(count);
    for (size_t i = 0; i < count; ++i) g_by_host.push_back({reinterpret_cast<uintptr_t>(table[i].fn), table[i].addr});
    std::sort(g_by_host.begin(), g_by_host.end());
}
#ifndef _WIN32
// shortcut: the translated function with the highest host entry at or below pc, if pc is within 256 KB of it (Windows reads exact unwind data); good enough for crash reports
uint32_t guest_function_for_host(const void* pc) {
    const uintptr_t address = reinterpret_cast<uintptr_t>(pc);
    auto it = std::upper_bound(g_by_host.begin(), g_by_host.end(), std::pair<uintptr_t, uint32_t>{address, 0xFFFFFFFFu});
    if (it == g_by_host.begin()) return 0;
    --it;
    return address - it->first < 256 * 1024 ? it->second : 0;
}
#else
uint32_t guest_function_for_host(const void* pc) {
    // x64 unwind data names the function containing pc exactly; chained (split hot/cold) entries lead to the primary.
    DWORD64 image = 0;
    auto* entry = RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(pc), &image, nullptr);
    for (int depth = 0; entry && depth < 8; ++depth) {
        const auto* info = reinterpret_cast<const uint8_t*>(image + entry->UnwindData);
        if (!((info[0] >> 3) & 4)) break; // UNW_FLAG_CHAININFO
        entry = reinterpret_cast<PRUNTIME_FUNCTION>(const_cast<uint8_t*>(info) + 4 + ((info[2] + 1) & ~1) * 2);
    }
    if (!entry) return 0;
    const uintptr_t begin = uintptr_t(image + entry->BeginAddress);
    auto it = std::lower_bound(g_by_host.begin(), g_by_host.end(), std::pair<uintptr_t, uint32_t>{begin, 0});
    return it != g_by_host.end() && it->first == begin ? it->second : 0;
}
#endif
std::vector<uint32_t> function_addresses() {
    std::vector<uint32_t> result;
    for (size_t i = 0; i < g_dense.size(); ++i) if (g_dense[i]) result.push_back(g_begin + uint32_t(i) * 4);
    return result;
}
bool has_function(uint32_t a) { return !(a & 3) && a - g_begin < g_bytes && g_dense[(a - g_begin) >> 2] != nullptr; }
#ifdef UC_VITA_CODE
void call_indirect(ppc::Ctx& c, uint32_t a) {
    const KeepPreserved keep(c);
    call_translated(c, a);
}
void call_translated(ppc::Ctx& c, uint32_t a) {
#else
void call_indirect(ppc::Ctx& c, uint32_t a) {
#endif
    if (has_function(a)) { g_dense[(a - g_begin) >> 2](c); return; }
    ppc::trap(a, "indirect call or jump to an address that is not a known function entry (add `entry <hex>` to project/uc.cfg)");
}
void hle_sc(ppc::Ctx&, uint32_t pc) { ppc::trap(pc, "sc (system call) is not implemented"); }
}  // namespace uc
#ifdef UC_VITA_AUDIT
#include <cstdio>
#include <set>
namespace ppcv {
void audit_rounding(int fpr) {
    static std::set<std::pair<uint32_t, int>> seen;
    const uint32_t function = uc::guest_function_for_host(__builtin_return_address(0));
    if (seen.insert({function, fpr}).second) std::fprintf(stderr, "[vita-audit] rounding %08X f%d\n", function, fpr);
}
void audit_region(uint32_t base, uint32_t ea) {
    static std::set<uint32_t> seen;
    const uint32_t function = uc::guest_function_for_host(__builtin_return_address(0));
    if (seen.insert(function).second) std::fprintf(stderr, "[vita-audit] region %08X base %08X address %08X\n", function, base, ea);
}
void audit_hardware(uint32_t ea) {
    static std::set<uint32_t> seen;   // the guest baton is held here
    const uint32_t function = uc::guest_function_for_host(__builtin_return_address(0));
    if (seen.insert(function).second) std::fprintf(stderr, "[vita-audit] hardware %08X   # accesses %08X\n", function, ea);
}
}
#endif
