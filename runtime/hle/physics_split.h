#pragma once
// The rigid bodies' step (80159BC0, up to 6 ms a frame on a Vita) on a second core, beside what follows it in the logic: 800503A4, 801CC1E0 and 8016C330.
// The step reads the frame's time step before it starts, uses the bodies and its own stack, and makes no sound and no random numbers. The game's thread waits for it before
//   801BC280             writes two words that the step sometimes reads
//   8003A864, 8003D1AC   the model pass takes the bodies' positions; the next logic step
//   the library itself   makes, moves or drops bodies (physics_wait_entry in game/entry_probe.h; two of its functions are replaced and ask by uc::physics_ready)
// UC_PHYSICS_SPLIT: 0 off, 1 the worker, but the game waits at once, 2 beside the game (console default). UC_PHYSICS_HOLD=1 (test): the worker starts only when somebody waits.
// UC_PHYSICS_CORE=<0..3>: its core on the console, 2 if not set. UC_PHYSICS_TIME=1: a line every 600 steps.
#include "../physics_hook.h"
#include <chrono>
namespace physics_split {
struct Split {
    Ctx ctx{}; const Ctx* game = nullptr; void (*step)(Ctx&) = nullptr;
    int mode = 0; bool hold = false, timing = false, started = false, open = false;   // open: the game's thread has not waited yet
    std::atomic<bool> busy{false}, wanted{false};
    std::exception_ptr error; uc::Doorbell bell;
    uint32_t polls = 0, steps = 0, waits = 0; double work = 0, waited = 0;
};
Split& state = *new Split;   // never destroyed, as the models' workers
double seconds() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
void* thread(void*) {
    Split& s = state;
#ifdef __vita__
    const char* const text = std::getenv("UC_PHYSICS_CORE"); const int core = text && text[0] >= '0' && text[0] <= '3' ? text[0] - '0' : 2;
    if (core != 3 || sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_SYSTEM) < 0) sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), uc::vita_core_mask(core == 3 ? 2 : core));
#endif
    for (;;) {
        s.bell.wait();
        for (unsigned turns = 0; s.hold && !s.wanted;) model_split::pause(turns);
        const double from = s.timing ? seconds() : 0;
        try { s.step(s.ctx); } catch (...) { s.error = std::current_exception(); }
        if (s.timing) s.work += seconds() - from;
        s.busy.store(false, std::memory_order_release);
    }
    return nullptr;
}
void finish() {
    Split& s = state;
    if (!s.busy.load(std::memory_order_acquire)) return;
    const double from = s.timing ? seconds() : 0;
    s.wanted = true;
    for (unsigned turns = 0; s.busy.load(std::memory_order_acquire);) model_split::pause(turns);
    if (s.timing) { ++s.waits; s.waited += seconds() - from; }
}
void ready(Ctx& c) {
    Split& s = state;
    if (!s.open || &c == &s.ctx || views_thread(c)) return;
    finish();
    if (&c != s.game) return;
    s.open = false;
    if (s.error) std::rethrow_exception(std::exchange(s.error, nullptr));
    const uint32_t before = c.poll_count, more = s.ctx.poll_count - s.polls, due = ((before & 0x7FFu) + more) >> 11;   // the safe points that came due in the step
    c.poll_count = before + more;
    if (s.timing && ++s.steps == 600) { std::fprintf(stderr, "[physics] 600 steps: work %.2f ms, %u waits %.2f ms\n", s.work, s.waits, s.waited); s.steps = s.waits = 0; s.work = s.waited = 0; }
    for (uint32_t i = 0; i < due; ++i) ppc::poll_slow(c);
}
bool beside(Ctx& c, void (*step)(Ctx&)) {
    Split& s = state;
    if (!s.mode || uc::rollback_memory_base) return false;
    ready(c);
    if (!s.started) {
        pthread_attr_t attributes; pthread_attr_init(&attributes); pthread_attr_setstacksize(&attributes, 1 << 20);
#ifdef __APPLE__
        pthread_attr_set_qos_class_np(&attributes, QOS_CLASS_USER_INTERACTIVE, 0);
#endif
        pthread_t id; if (pthread_create(&id, &attributes, thread, nullptr)) throw std::runtime_error("cannot start the physics thread");
        pthread_attr_destroy(&attributes); pthread_detach(id); s.started = true;
    }
    s.ctx = c; s.ctx.r[1] = uc::kPhysicsStackTop - 16; ppc::wr32(s.ctx, s.ctx.r[1], 0);
    s.polls = c.poll_count; s.game = &c; s.step = step; s.wanted = false; s.open = true; s.busy = true;
    s.bell.ring();
    if (s.mode == 1) ready(c);
    return true;
}
}   // namespace physics_split
void physics_wait(Ctx& c) { if (physics_split::state.open) [[unlikely]] physics_split::ready(c); }
void physics_finish() { physics_split::finish(); }   // the end of a run, a memory mark
bool physics_thread(const Ctx& c) { return &c == &physics_split::state.ctx; }
void physics_setup() {   // from the frame: the console sets its options in main()
    static const bool once = [] {
        auto& s = physics_split::state; const auto on = [](const char* name) { const char* text = std::getenv(name); return text ? std::atoi(text) : 0; };
        s.mode = std::getenv("UC_PHYSICS_SPLIT") ? on("UC_PHYSICS_SPLIT") : model_split::kDefault; s.hold = on("UC_PHYSICS_HOLD") != 0; s.timing = on("UC_PHYSICS_TIME") != 0;
        if (s.mode) { uc::physics_beside = physics_split::beside; uc::physics_ready = physics_split::ready; }
        return true;
    }(); (void)once;
}
