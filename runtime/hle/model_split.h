#pragma once
// The models of a group on two cores (docs/spikes/V1-vita-cpu-and-translator.md, "The loop to split"). 80380EC8 runs one pass (r4) over a group:
// something for the group itself, then every child (virtual function at +12). Pass 1 computes the poses, 2 and 4 what drawing needs from them. Both cores take the children in order from one list. What the children share, and what happens to it here:
//   scratch memory behind accessor functions  the worker has its own (model_scratch); nothing depends on what an earlier child left in it
//   80538508, a rotation                      80198EB8 hands it to 8018DD4C in static memory; the worker has its own (model_rotation)
//   the locked cache                          not used while the split is on (model_no_locked_cache): the game then works in ordinary memory, as it does when the cache is taken
//   sound events and random numbers           in the original order, on the game's own thread (model_gate)
//   safe points (interrupts, thread switches) none while both cores work; the ones that came due follow after the group
// What a group leaves in the scratch memory and below the stack pointer depends on which core ran which child, and the game copies such bytes along with structures it has not
// filled in completely. UC_MODEL_WIPE=1 (test) overwrites both, the stack also before every child, and gives the two cores stacks with the same lower address halves: then the memory of two runs can be compared word by word.
// UC_MODEL_SPLIT=0 off, 1 serial replay of the split, 2 threaded (console default).
// UC_MODEL_CORE and UC_MODEL_CORE2 select cores 0..3. The first helper has core 2. The second one works by default only where the system's core is open to programs, and there;
// on core 1 it holds up the graphics reader. UC_MODEL_WORKERS=1 or 2 decides otherwise.
#if !defined(UC_TRACE_MEM)
#include "../doorbell.h"
#include <atomic>
#include <pthread.h>
#include <utility>
#ifdef __vita__
#include "../vita_cores.h"
#endif
#ifdef UC_MODEL_AUDIT
namespace uc { extern thread_local bool model_thread; }
#endif
void hle_PSMTXConcat(Ctx&);
namespace model_split {
#ifdef __vita__
constexpr int kDefault = 2;
#else
constexpr int kDefault = 0;
#endif
constexpr uint32_t kNone = 0xFFFFFFFFu, kSmall = 8;   // a group with fewer children stays on one core
int mode = 0;   // read at the first group: the console sets its options in main()

constexpr int kWorkers = 2;
struct Worker {
    Ctx ctx{};                               // its registers
    uint32_t scratch = 0, stack = 0;         // its scratch memory and the top of its guest stack
    float scratch_float = 0; uint32_t scratch_object[2] = {};
    std::atomic<uint32_t> asked{0};          // guest function that the game's thread is to run with these registers; 0: none
    std::atomic<bool> busy{false};
    std::exception_ptr error;
    uc::Doorbell bell; bool started = false;
};
struct Split {
    Worker workers[kWorkers];
    int helpers = 1;                         // how many of them work: UC_MODEL_WORKERS
    const Ctx* game = nullptr;               // the registers of the game's thread, which computes the group
    bool active = false, threaded = false;   // written by the game's thread while the workers are idle
    std::atomic<const Worker*> serving{nullptr};   // whose function the game's thread runs now
    uint32_t children = 0, count = 0, pass = 0, r5 = 0, r6 = 0, lr = 0;   // of the group; r5, r6: what every child is called with
    std::atomic<uint32_t> next{0}, at[1 + kWorkers] = {kNone, kNone, kNone};   // the child each core (0: the game's, 1 and 2: the workers') works on (never above the real one), kNone: none
    std::atomic<bool> stop{false}, failed{false};
    Split() { workers[0].scratch = uc::kModelScratch; workers[0].stack = uc::kModelStackTop; workers[1].scratch = uc::kModelScratch2; workers[1].stack = uc::kModelStackTop2; }
};
Split& state = *new Split;   // never destroyed: a worker may still wait on it when the program ends
struct Stopped {};
Worker* worker_of(const Ctx& c) { for (Worker& w : state.workers) if (&c == &w.ctx) return &w; return nullptr; }
// True if no other core works on a child before the one of this core.
bool first(const Split& s, int core) {
    const uint32_t mine = s.at[core].load();
    for (int i = 0; i <= s.helpers; ++i) if (i != core && s.at[i].load() < mine) return false;
    return true;
}

inline void pause(unsigned& turns) {
    if (++turns < 64) return;
#ifdef __vita__
    sceKernelDelayThread(turns < 256 ? 10 : 50);
#else
    sched_yield();
#endif
}
bool wipe = false;   // UC_MODEL_WIPE
void wipe_stack(Ctx& c) { std::memset(ppc::hp(c, c.r[1] - 0x3000), 0xA5, 0x3000); }
void child(Ctx& c, const Split& s, uint32_t index, const uint32_t* kept) {
    const uint32_t sp = c.r[1];
    if (wipe) [[unlikely]] { if (kept) c.r[1] = uc::kModelScratch + 0xFFF0u; wipe_stack(c); }
    if (kept) std::memcpy(c.r + 14, kept + 14, 18 * sizeof(uint32_t));
    const uint32_t object = ppc::rd32(c, s.children + 4 * index);
    c.r[3] = object; c.r[4] = s.pass; c.r[5] = s.r5; c.r[6] = s.r6; c.lr = s.lr;
    c.r[12] = c.ctr = ppc::rd32(c, ppc::rd32(c, object) + 12);
    uc::call_indirect(c, c.ctr);
    c.r[1] = sp;
}
uint32_t take(Split& s, int core) {
    s.at[core] = s.next.load();   // first a lower bound, so that the other core never sees this one idle while it takes a child
    const uint32_t index = s.next.fetch_add(1);
    s.at[core] = index < s.count ? index : kNone;
    return index < s.count ? index : kNone;
}
// The game's thread: runs what the workers have asked for, as soon as no earlier child is unfinished.
void serve(Split& s) {
    for (int i = 0; i < s.helpers; ++i) {
        Worker& w = s.workers[i];
        const uint32_t function = w.asked.load(std::memory_order_acquire);
        if (!function || !first(s, i + 1)) continue;
        struct Serving { Split& s; ~Serving() { s.serving = nullptr; } };
        { Serving serving{s}; s.serving = &w; uc::call_translated(w.ctx, function); }
        w.asked.store(0, std::memory_order_release);
    }
}
bool busy(const Split& s) { for (const Worker& w : s.workers) if (w.busy.load(std::memory_order_acquire)) return true; return false; }
void work(Split& s, int index) {
    Worker& w = s.workers[index];
    try {
        for (uint32_t i; !s.stop && (i = take(s, index + 1)) != kNone;) child(w.ctx, s, i, nullptr);
    } catch (const Stopped&) {
    } catch (...) { w.error = std::current_exception(); s.failed = true; }
    s.at[index + 1] = kNone;
    w.busy.store(false, std::memory_order_release);
}
void* thread(void* argument) {
    Split& s = state; const int index = int(reinterpret_cast<intptr_t>(argument));
#ifdef __vita__
    const char* const text = std::getenv(index ? "UC_MODEL_CORE2" : "UC_MODEL_CORE");
    // The second high-priority helper otherwise preempts the graphics reader on core 1.
    const int usual = 2 - index;
    const int core = text && text[0] >= '0' && text[0] <= '3' && !text[1] ? text[0] - '0' : index && uc::vita_fourth_core() ? 3 : usual;
    const int mask = core == 3 ? SCE_KERNEL_CPU_MASK_SYSTEM : uc::vita_core_mask(core);
    const SceUID self = sceKernelGetThreadId();
    const int rc = sceKernelChangeThreadCpuAffinityMask(self, mask);
    if (core == 3) {
        const int got = sceKernelGetThreadCpuAffinityMask(self);
        const bool fallback = core == 3 && (rc < 0 || got != mask);
        const int retry = fallback ? sceKernelChangeThreadCpuAffinityMask(self, uc::vita_core_mask(usual)) : 0;
        const int actual = fallback ? sceKernelGetThreadCpuAffinityMask(self) : got;
        std::fprintf(stderr, "[model-core] worker=%d request=%d rc=%08X got=%08X fallback=%d retry=%08X actual=%08X\n",
                     index + 1, core, unsigned(rc), unsigned(got), int(fallback), unsigned(retry), unsigned(actual));
    }
    uc::vita_short_jobs_first();   // the views may be drawing on the same core (views_split.h), at the end of a frame for 7 ms
#endif
#ifdef UC_MODEL_AUDIT
    uc::model_thread = true;
#endif
    for (;;) { s.workers[index].bell.wait(); work(s, index); }
    return nullptr;
}
void start(Split& s, int index) {
    Worker& w = s.workers[index];
    if (!w.started) {
        pthread_attr_t attributes; pthread_attr_init(&attributes); pthread_attr_setstacksize(&attributes, 1 << 20);
#ifdef __APPLE__
        pthread_attr_set_qos_class_np(&attributes, QOS_CLASS_USER_INTERACTIVE, 0);
#endif
        pthread_t id;
        if (pthread_create(&id, &attributes, thread, reinterpret_cast<void*>(intptr_t(index)))) throw std::runtime_error("cannot start the model thread");
        pthread_attr_destroy(&attributes); pthread_detach(id); w.started = true;
    }
    w.busy = true;
    w.bell.ring();
}
// The end of a group, also when an exception leaves it: the workers are idle afterwards.
struct Finish {
    Split& s; bool ok = false;
    ~Finish() {
        if (!ok) s.stop = true;
        for (unsigned turns = 0; busy(s);) pause(turns);
        s.stop = false; s.active = false; for (Worker& w : s.workers) w.asked = 0;
        for (auto& at : s.at) at = kNone;
    }
};
}   // namespace model_split

// Sound events and random numbers: a child may only go on when every earlier child is done, and only the game's own thread runs them. True: done, by that thread.
bool model_gate(Ctx& c, uint32_t function) {
    using namespace model_split;
    if (!mode) return false;
    Split& s = state;
    if (Worker* const w = worker_of(c)) {
        if (!s.threaded || s.serving == w) return false;
        w->asked.store(function, std::memory_order_release);
        for (unsigned turns = 0; w->asked.load(std::memory_order_acquire);) { if (s.stop) throw Stopped{}; pause(turns); }
        return true;
    }
    if (!s.active || !s.threaded || &c != s.game || s.serving) return false;   // also an interrupt handler or another guest thread: not a model, nothing to wait for
    for (unsigned turns = 0; !first(s, 0) && !s.failed;) { serve(s); pause(turns); }
    return false;
}
bool views_thread(const Ctx&);
bool model_no_locked_cache(Ctx& c) { if (!model_split::state.active && !views_thread(c)) return false; c.r[3] = 0; return true; }
// The accessors of the shared scratch memory, for the worker's registers.
bool model_scratch(Ctx& c, uint32_t function) {
    using namespace model_split;
    if (views_thread(c)) {   // skinning uses the first of them
        if (function < 0x8037A580u) throw std::logic_error("shared scratch memory on the views' thread");
        c.r[3] = uc::kViewsScratch + (function == 0x8037A58Cu ? 0x6000u : 0); return true;
    }
    if (!mode) return false;
    Worker* const w = worker_of(c);
    if (!w) return false;
    Worker& s = *w;
    switch (function) {
    case 0x8037A580u: case 0x8037A59Cu: case 0x8037A5A8u: case 0x8037A5B4u: case 0x8037A5C0u: c.r[3] = s.scratch; return true;
    case 0x8037A58Cu: c.r[3] = s.scratch + 0x6000u; return true;
    case 0x80056360u: s.scratch_float = float(c.f[1]); return true;
    case 0x80056368u: c.f[1] = c.ps1[1] = s.scratch_float; return true;
    case 0x80137A60u: s.scratch_object[1] = s.scratch_object[0]; s.scratch_object[0] = c.r[3]; return true;
    case 0x80137A70u: s.scratch_object[0] = s.scratch_object[1] = 0; return true;
    case 0x80137A80u: c.r[3] = s.scratch_object[0] = s.scratch_object[1]; s.scratch_object[1] = 0; return true;
    case 0x80137A94u: case 0x80137AA0u: c.r[4] = c.r[3]; c.r[3] = s.scratch_object[0]; uc::call_translated(c, 0x802A703Cu); return true;
    }
    return false;
}
// 8013939C (r3: to) and 8013932C (r4: from) copy a rotation.
void model_rotation(Ctx& c, int pointer) {
    if (c.r[pointer] == uc::kModelRotation && views_thread(c)) c.r[pointer] = uc::kViewsScratch + 0x7000u;
    if (c.r[pointer] == uc::kModelRotation && model_split::mode) if (const auto* w = model_split::worker_of(c)) c.r[pointer] = w->scratch + 0x7000u;
}
bool views_thread(const Ctx& c);   // runtime/hle/views_split.h
bool physics_thread(const Ctx& c);   // runtime/hle/physics_split.h
// ppc::poll_slow. A group can also belong to the views, beside which the game's thread goes on and keeps its safe points.
bool model_poll_held(Ctx& c) { return views_thread(c) || physics_thread(c) || (model_split::state.active && (&c == model_split::state.game || model_split::worker_of(c))); }
bool vita_model_group(Ctx& c) {
    using namespace model_split;
    if (views_thread(c)) return false;   // skinning on the views' thread: the helper belongs to the game's
    static const bool on = (mode = [] { const char* text = std::getenv("UC_MODEL_SPLIT"); wipe = std::getenv("UC_MODEL_WIPE") != nullptr; return text ? std::atoi(text) : kDefault; }()) != 0;
    static const int helpers = [] { const char* text = std::getenv("UC_MODEL_WORKERS");
#ifdef __vita__
        if (!text) return uc::vita_fourth_core() ? 2 : 1;
#endif
        return text && text[0] == '2' ? 2 : 1;
    }();
    const uint32_t pass = c.r[4];
    static const uint32_t passes = [] { const char* text = std::getenv("UC_MODEL_PASSES"); return text ? uint32_t(std::strtoul(text, nullptr, 0)) : 0x16u; }();   // bit n: pass n (test)
    if (!on || (pass != 1 && pass != 2 && pass != 4) || !(passes >> pass & 1) || uc::rollback_memory_base) return false;
    Split& s = state;
    const uint32_t group = c.r[3], parent = c.r[5], r6 = c.r[6], back = c.lr;
    if (s.active || ppc::rd32(c, group + 228) < kSmall) return false;                      // a group inside a child, or a small one: the original function
    if (ppc::rd32(c, group + 212) && (ppc::rd16(c, group + 218) & pass)) return false;   // the group has a callback for this pass
    uint32_t kept[32]; std::memcpy(kept, c.r, sizeof kept);
    const uint32_t sp = c.r[1] - 48;
    ppc::wr32(c, sp, c.r[1]); ppc::wr32(c, sp + 52, back); ppc::wr32(c, sp + 8, parent); c.r[1] = sp;
    s.r5 = parent; s.r6 = r6; s.lr = pass == 2 ? 0x80381114u : 0x8038123Cu;
    if (pass == 1) {   // the group's own matrix
        c.r[4] = r6; c.r[5] = sp + 8; c.lr = 0x80380FC8u; c.r[12] = c.ctr = ppc::rd32(c, ppc::rd32(c, group) + 48);
        uc::call_indirect(c, c.ctr);
        s.r5 = ppc::rd32(c, sp + 8); s.r6 = group + 60; s.lr = 0x80381040u;
    } else if (pass == 4) {   // the same as the camera sees it
        c.r[3] = r6; c.r[4] = group + 60; c.r[5] = group + 108; c.lr = 0x803811C8u;
        hle_PSMTXConcat(c);
    }
    s.count = ppc::rd32(c, group + 228); s.children = ppc::rd32(c, group + 220); s.pass = pass;
    s.game = &c; s.helpers = helpers;
    for (int i = 0; i < helpers; ++i) { Worker& w = s.workers[i]; w.ctx = c; w.ctx.r[1] = w.stack - 16; ppc::wr32(w.ctx, w.ctx.r[1], 0); }
    const uint32_t polls = c.poll_count;
    s.next = 0; for (int i = 0; i <= helpers; ++i) s.at[i] = 0; s.threaded = mode == 2; s.active = true;

    {
        Finish finish{s};
        if (s.threaded) {
            for (int i = 0; i < helpers; ++i) start(s, i);
            for (uint32_t i; !s.failed && (i = take(s, 0)) != kNone;) { child(c, s, i, kept); s.at[0] = kNone; serve(s); }
            s.at[0] = kNone;
            for (unsigned turns = 0; busy(s);) { serve(s); pause(turns); }
        } else for (uint32_t i = 0; i < s.count; ++i) { const uint32_t core = i % (helpers + 1); child(core ? s.workers[core - 1].ctx : c, s, i, core ? nullptr : kept); }
        finish.ok = true;
    }
    if (wipe) [[unlikely]] {
        wipe_stack(c);
        std::memset(ppc::hp(c, 0x806A5600u), 0xA5, 0x618C); std::memset(ppc::hp(c, uc::kModelRotation), 0xA5, 16);
        std::memset(ppc::hp(c, 0x806C3A90u), 0xA5, 4); std::memset(ppc::hp(c, 0x806C3C68u), 0xA5, 8);
    }
    if (s.failed) { s.failed = false; std::exception_ptr error; for (Worker& w : s.workers) if (auto e = std::exchange(w.error, nullptr)) error = e; std::rethrow_exception(error); }
    if (ppc::rd32(c, group + 228) != s.count) throw std::logic_error("a model changed its group");
    std::memcpy(c.r + 13, kept + 13, 19 * sizeof(uint32_t)); c.r[1] = sp + 48; c.lr = back;
    uint32_t total = c.poll_count - polls; for (int i = 0; i < helpers; ++i) total += s.workers[i].ctx.poll_count - polls;
    const uint32_t due = ((polls & 0x7FFu) + total) >> 11;
    c.poll_count = polls + total;
    for (uint32_t i = 0; i < due; ++i) ppc::poll_slow(c);
    return true;
}
#endif
