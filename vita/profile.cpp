#include "profile.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <vector>
#include <psp2/kernel/processmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/threadmgr.h>
#ifdef UC_LIBPERF
#include "libperf.h"
#endif

extern "C" {   // in VitaSDK's stubs, not in its headers
int sceKernelGetThreadContextForVM(SceUID thread, void* cpu, void* vfp);
int sceKernelSuspendThreadForVM(SceUID thread);
int sceKernelResumeThreadForVM(SceUID thread);
}
namespace {
struct Event { uint8_t code; const char* name; };
constexpr std::array<std::array<Event, 6>, 2> kBanks{{
    {{{0x68, "instr"}, {0x60, "icache_stall"}, {0x61, "dcache_stall"}, {0x82, "itlb_stall"}, {0x83, "dtlb_stall"}, {0x81, "write_stall"}}},
    {{{0x68, "instr"}, {0x66, "no_dispatch"}, {0x67, "issue_empty"}, {0x01, "icache_miss"}, {0x03, "dcache_miss"}, {0x10, "mispredict"}}}}};
std::atomic<SceUID> g_target{0};
std::atomic<uint32_t> g_stack_end{0};
std::atomic<bool> g_taking{false};   // the sampler may hold the target suspended
std::atomic<bool> g_sampling{false};
SceUID g_sampler = -1;
int g_file = -1;
bool g_counters = false;
size_t g_bank = 0;
uint64_t g_cycles = 0, g_retraces = 0, g_last_us = 0, g_wall_us = 0, g_run_us = 0, g_last_run = 0;
uint32_t g_interrupts = 0, g_preempted = 0, g_released = 0, g_last_counts[3]{};
std::array<uint64_t, 6> g_sums{};

constexpr int kIllegalSize = int(0x8002000B);
// A sample: kMagic, the words that follow the header, the retrace, 0, the registers (r0 is word 2 of them, sp 15, lr 16, pc 17), then the whole stack from sp to its end, so that
// tools/vita_profile/calltree.py can unwind it exactly with the program's exception tables (.ARM.exidx). One frame of a translated function can be 1.7 KB.
constexpr uint32_t kMagic = 0x53504355;
constexpr unsigned kHeaderWords = 4, kRegisterWords = 24, kStackPointer = 15, kMostStackWords = 16384, kBufferWords = 2 * (kHeaderWords + kRegisterWords + kMostStackWords);
std::atomic<uint32_t> g_retrace{0};
int sampler(SceSize, void*) {
    static uint32_t cpu[kRegisterWords + 256], vfp[256], out[kBufferWords];
    const char* const text = std::getenv("UC_PROFILE_FROM");   // the first retrace to sample
    const uint32_t from = text ? uint32_t(std::strtoul(text, nullptr, 10)) : 0;
    unsigned cut = 0; uint32_t deepest = 0;
    size_t used = 0; unsigned failures = 0, cpu_size = 0, vfp_size = 0;
    while (g_sampling) {
        sceKernelDelayThread(3100);   // not a divisor of the retrace
        if (g_retrace < from) continue;
        if (used + kHeaderWords + kRegisterWords + kMostStackWords > std::size(out)) { sceIoWrite(g_file, out, used * 4); used = 0; }
        uint32_t stack_words = 0;
        g_taking = true;
        const SceUID target = g_target;
        if (!target) { g_taking = false; continue; }
        int result = sceKernelSuspendThreadForVM(target);
        if (result >= 0) {
            if (cpu_size) { cpu[0] = cpu_size; vfp[0] = vfp_size; result = sceKernelGetThreadContextForVM(target, cpu, vfp_size ? vfp : nullptr); }
            else {   // the structures' sizes are not documented: the kernel refuses every wrong one
                result = kIllegalSize;
                for (unsigned c = 4; c <= kRegisterWords * 4 && result == kIllegalSize; c += 4) {
                    cpu[0] = c; result = sceKernelGetThreadContextForVM(target, cpu, nullptr);
                    if (result != kIllegalSize) cpu_size = c;
                }
            }
            if (result >= 0 && cpu_size) {
                const uint32_t sp = cpu[kStackPointer], end = g_stack_end, words = sp < end ? (end - sp) / 4 : 0;
                stack_words = std::min<uint32_t>(words, kMostStackWords);
                cut += words > kMostStackWords; deepest = std::max(deepest, words);
                std::memcpy(out + used + kHeaderWords + kRegisterWords, reinterpret_cast<const void*>(uintptr_t(sp)), stack_words * 4);
            }   // before it runs on
            sceKernelResumeThreadForVM(target);
            g_taking = false;
            if (failures == 0) { static bool told = false; if (!told) { told = true; std::fprintf(stderr, "[profile] register structure: %u bytes, result %08X\n", cpu_size, unsigned(result)); } }
        }
        g_taking = false;
        if (result < 0) {
            if (++failures == 20) { std::fprintf(stderr, "[profile] no samples: %08X\n", unsigned(result)); break; }
            continue;
        }
        const uint32_t header[kHeaderWords] = {kMagic, kRegisterWords + stack_words, g_retrace, 0};
        std::memcpy(out + used, header, sizeof header);
        std::memcpy(out + used + kHeaderWords, cpu, kRegisterWords * 4);
        used += kHeaderWords + kRegisterWords + stack_words;
    }
    if (used) sceIoWrite(g_file, out, used * 4);
    std::fprintf(stderr, "[profile] deepest stack %u bytes, %u samples cut\n", unsigned(deepest * 4), cut);
    return 0;
}
#ifdef UC_LIBPERF
void count_from_zero(SceUID thread) {   // 0: the calling thread
    scePerfArmPmonStop(thread);
    for (unsigned i = 0; i < 6; ++i) scePerfArmPmonSelectEvent(thread, i, kBanks[g_bank][i].code);
    scePerfArmPmonReset(thread);
    scePerfArmPmonStart(thread);
}
#endif
// Known work, timed by the clock and by the counters: shows whether the counters can be trusted and what the C++ runtime's basic calls cost on the console.
thread_local volatile unsigned t_value;
volatile unsigned g_sink;
template <class Work> void calibrate(const char* name, unsigned count, Work work) {
#ifdef UC_LIBPERF
    if (g_counters) count_from_zero(0);
#endif
    const uint64_t start = sceKernelGetProcessTimeWide();
    for (unsigned i = 0; i < count; ++i) work(i);
    const double us = double(sceKernelGetProcessTimeWide() - start);
    SceUInt32 cycles = 0, instructions = 0;
#ifdef UC_LIBPERF
    if (g_counters) { scePerfArmPmonGetCounterValue(0, SCE_PERF_ARM_PMON_CYCLE_COUNTER, &cycles); scePerfArmPmonGetCounterValue(0, 0, &instructions); }
#endif
    std::fprintf(stderr, "[calibrate] %-14s %8.1f ns each, total %.1f ms, counted %.2fM cycles = %.1f ms at 500 MHz, %.2fM instructions\n", name, us * 1000 / count, us / 1000, cycles / 1e6, cycles / 5e5, instructions / 1e6);
}
void calibrate_all() {
    static std::mutex mutex; static std::shared_mutex shared; static std::atomic<unsigned> atomic{0};
    static std::vector<uint8_t> from(4 << 20), to(4 << 20);
    calibrate("arithmetic", 20000000, [](unsigned i) { g_sink = i * 7; });
    calibrate("mutex", 20000, [](unsigned) { std::lock_guard lock(mutex); });
    calibrate("shared_mutex", 20000, [](unsigned) { std::shared_lock lock(shared); });
    calibrate("thread_local", 20000, [](unsigned) { t_value = t_value + 1; });
    calibrate("steady_clock", 20000, [](unsigned) { g_sink = unsigned(std::chrono::steady_clock::now().time_since_epoch().count()); });
    calibrate("atomic add", 200000, [](unsigned) { atomic.fetch_add(1); });
    calibrate("malloc 64", 20000, [](unsigned) { std::free(std::malloc(64)); });
    calibrate("shared_ptr", 20000, [](unsigned) { auto p = std::make_shared<int>(1); auto q = p; g_sink = *q; });
    calibrate("memcpy 4 MB", 8, [](unsigned) { std::memcpy(to.data(), from.data(), from.size()); });
    calibrate("float to int64", 200000, [](unsigned i) { g_sink = unsigned(int64_t(double(i) * 1.5)); });
}
}
namespace uc {
void vita_profile_start(const char* samples_path) {
    SceKernelModuleInfo info{}; info.size = sizeof info;
    SceUID modules[1]; SceSize count = 1;
    if (sceKernelGetModuleList(0xFF, modules, &count) >= 0 && sceKernelGetModuleInfo(modules[0], &info) >= 0)
        std::fprintf(stderr, "[profile] module %s code at %08X\n", info.module_name, unsigned(reinterpret_cast<uintptr_t>(info.segments[0].vaddr)));
    std::fprintf(stderr, "[profile] function vita_profile_start at %08X\n", unsigned(reinterpret_cast<uintptr_t>(&vita_profile_start)));   // checks the address above
#ifdef UC_LIBPERF
    int status = 0;
    const SceUID module = sceKernelLoadStartModule("app0:libperf.suprx", 0, nullptr, 0, nullptr, &status);
    g_counters = module >= 0 && status == SCE_KERNEL_START_SUCCESS;
    if (!g_counters) std::fprintf(stderr, "[profile] no CPU counters: module %08X status %08X\n", unsigned(module), unsigned(status));
#endif
    calibrate_all();
    g_file = sceIoOpen(samples_path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    g_sampling = g_file >= 0;
    g_sampler = sceKernelCreateThread("sampler", sampler, 64, 0x4000, 0, SCE_KERNEL_CPU_MASK_USER_2, nullptr);
    if (g_sampler >= 0) sceKernelStartThread(g_sampler, 0, nullptr);
}
void vita_profile_this_thread() {
    SceKernelThreadInfo info{}; info.size = sizeof info;
    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) >= 0) g_stack_end = uint32_t(uintptr_t(info.stack)) + uint32_t(info.stackSize);
    g_target = sceKernelGetThreadId();
#ifdef UC_LIBPERF
    if (g_counters) count_from_zero(0);
#endif
}
void vita_profile_leave() {
    g_target = 0;
    while (g_taking) sceKernelDelayThread(100);
}
void vita_profile_retrace() {   // the callback runs on whichever guest thread is idle, so everything here names the thread
    ++g_retrace;
    const SceUID target = g_target;
    if (!target) return;
    SceKernelThreadInfo info{}; info.size = sizeof info;   // the system's own account of the thread, to compare with the counters
    if (sceKernelGetThreadInfo(target, &info) < 0) return;
    const uint64_t now = sceKernelGetProcessTimeWide(), run = uint64_t(info.runClocks);
    if (g_last_us) {
        g_wall_us += now - g_last_us; g_run_us += run - g_last_run;
        g_interrupts += info.intrPreemptCount - g_last_counts[0]; g_preempted += info.threadPreemptCount - g_last_counts[1]; g_released += info.threadReleaseCount - g_last_counts[2];
    }
    g_last_us = now; g_last_run = run; g_last_counts[0] = info.intrPreemptCount; g_last_counts[1] = info.threadPreemptCount; g_last_counts[2] = info.threadReleaseCount;
#ifdef UC_LIBPERF
    if (!g_counters) return;
    const SceUID counted = target == sceKernelGetThreadId() ? 0 : target;
    SceUInt32 value = 0;
    if (scePerfArmPmonGetCounterValue(counted, SCE_PERF_ARM_PMON_CYCLE_COUNTER, &value) >= 0) g_cycles += value;
    for (unsigned i = 0; i < 6; ++i) if (scePerfArmPmonGetCounterValue(counted, i, &value) >= 0) g_sums[i] += value;
    ++g_retraces;
    count_from_zero(counted);
#endif
}
std::string vita_profile_line() {
    if (!g_cycles) return {};
    char text[512];
    int at = std::snprintf(text, sizeof text, "[counters] retraces %u cycles %.1fM", unsigned(g_retraces), g_cycles / 1e6);
    for (unsigned i = 0; i < 6; ++i) at += std::snprintf(text + at, sizeof text - at, " %s %.2fM", kBanks[g_bank][i].name, g_sums[i] / 1e6);
    std::snprintf(text + at, sizeof text - at, " | wall %.1f ms, on the CPU %.1f ms, interrupts %u preempted %u waits %u", g_wall_us / 1e3, g_run_us / 1e3, unsigned(g_interrupts), unsigned(g_preempted), unsigned(g_released));
    g_wall_us = g_run_us = 0; g_interrupts = g_preempted = g_released = 0;
    g_cycles = g_retraces = 0; g_sums = {};
    g_bank = (g_bank + 1) % kBanks.size();
#ifdef UC_LIBPERF
    if (g_counters) count_from_zero(g_target == sceKernelGetThreadId() ? 0 : SceUID(g_target));
#endif
    return text;
}
void vita_profile_stop() {
    if (!g_sampling.exchange(false)) return;
    sceKernelWaitThreadEnd(g_sampler, nullptr, nullptr);
    sceIoClose(g_file);
}
}
