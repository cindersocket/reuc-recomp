#pragma once
// The hit meshes of the actors on a second core. 800A41C4 moves the vertices of one hit mesh with the joints of its model; the actors' second step (8003D250) calls it about 85 times
// in a crowded frame, 2 to 3 ms on a Vita. It reads the mesh, the joints' matrices and the pool it takes its memory from, and nothing of the rest of that step touches any of them
// (memory traces of the fight and the late scene). The worker does the calls in their order, so every mesh gets the same memory as before. It is waited for before
//   8003A900             the first that changes the joints again, whichever thread runs it (views_split.h)
//   8003E534             the test of a segment against such a mesh
//   800A3280, 800A39C0, 800A4144   the pool
//   8003D1AC             the next logic step; so the rigid bodies' step, whose guest stack this borrows, never runs at the same time
// UC_HIT_MESHES: 0 off, 1 the worker, but the game waits at once, 2 beside the game. Off by default: it takes 1 to 2 ms from the game's thread, but the frame then waits that much longer for the command reader (docs/spikes/V2-vita-renderer.md). UC_HIT_MESHES_HOLD=1 (test): the worker starts only when somebody waits.
#if !defined(UC_TRACE_MEM)
namespace hit_mesh_split {
constexpr uint32_t kMove = 0x800A41C4u, kJobs = 256;
struct Job { uint32_t r3, r4, r5; };
struct Split {
    Ctx ctx{}; const Ctx* game = nullptr;
    int mode = 0; bool hold = false, started = false, window = false, open = false;   // window: the second step is running; open: the game's thread has not waited yet
    Job jobs[kJobs];
    std::atomic<uint32_t> posted{0}, done{0};
    std::atomic<bool> closed{true}, wanted{false};   // closed: no more jobs in this step
    uint32_t polls = 0; std::exception_ptr error; uc::Doorbell bell;
};
Split& state = *new Split;   // never destroyed, as the models' workers
void* thread(void*) {
    Split& s = state;
#ifdef __vita__
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), uc::vita_core_mask(2));
    uc::vita_short_jobs_first();   // the views on this core wait for it
#endif
    for (;;) {
        s.bell.wait();
        for (unsigned turns = 0;;) {
            const uint32_t next = s.done.load(std::memory_order_relaxed);
            const bool last = s.closed.load(std::memory_order_acquire);   // before posted: nothing is posted once it is set
            if (next == s.posted.load(std::memory_order_acquire)) { if (last) break; model_split::pause(turns); continue; }
            if (s.hold && !s.wanted) { model_split::pause(turns); continue; }
            const Job& job = s.jobs[next % kJobs];
            s.ctx.r[3] = job.r3; s.ctx.r[4] = job.r4; s.ctx.r[5] = job.r5;
            try { if (!s.error) uc::call_translated(s.ctx, kMove); } catch (...) { s.error = std::current_exception(); }
            s.done.store(next + 1, std::memory_order_release); turns = 0;
        }
    }
    return nullptr;
}
void finish() {
    Split& s = state;
    s.wanted = true;
    for (unsigned turns = 0; s.done.load(std::memory_order_acquire) != s.posted.load(std::memory_order_acquire);) model_split::pause(turns);
}
void ready(Ctx& c) {
    Split& s = state;
    if (&c == &s.ctx) return;
    finish();
    if (&c != s.game || !s.open) return;
    s.open = false; s.closed.store(true, std::memory_order_release);
    if (s.error) std::rethrow_exception(std::exchange(s.error, nullptr));
    const uint32_t before = c.poll_count, more = s.ctx.poll_count - s.polls, due = ((before & 0x7FFu) + more) >> 11;   // the safe points that came due in the calls
    c.poll_count = before + more;
    for (uint32_t i = 0; i < due; ++i) ppc::poll_slow(c);
}
}   // namespace hit_mesh_split
bool hit_mesh_beside(Ctx& c) {   // 800A41C4
    using namespace hit_mesh_split;
    Split& s = state;
    if (!s.window || &c != s.game) return false;
    if (!s.open) {
        finish();   // of the step before: the worker is not using its registers
        if (!s.started) { uc::start_worker(thread, nullptr, "cannot start the hit mesh thread"); s.started = true; }
        s.ctx = c; s.ctx.r[1] = uc::kPhysicsStackTop - 16; ppc::wr32(s.ctx, s.ctx.r[1], 0);
        s.polls = c.poll_count; s.wanted = false; s.open = true; s.closed = false;
        s.bell.ring();
    }
    const uint32_t at = s.posted.load(std::memory_order_relaxed);
    for (unsigned turns = 0; at - s.done.load(std::memory_order_acquire) == kJobs;) { s.wanted = true; model_split::pause(turns); }
    s.jobs[at % kJobs] = {c.r[3], c.r[4], c.r[5]};
    s.posted.store(at + 1, std::memory_order_release);
    if (s.mode == 1) ready(c);
    return true;
}
void hit_mesh_wait(Ctx& c) { if (hit_mesh_split::state.mode) hit_mesh_split::ready(c); }
void hit_mesh_finish() { hit_mesh_split::finish(); }   // the end of a run, a memory mark
bool hit_mesh_thread(const Ctx& c) { return &c == &hit_mesh_split::state.ctx; }
void hit_mesh_window(Ctx& c, bool on) {   // around 8003D250
    using namespace hit_mesh_split;
    Split& s = state;
    static const bool once = [&] {
        const char* const text = std::getenv("UC_HIT_MESHES"); s.mode = text ? std::atoi(text) : 0; s.hold = std::getenv("UC_HIT_MESHES_HOLD") != nullptr; return true;
    }(); (void)once;
    if (on) s.game = &c;
    s.window = on && s.mode && !uc::rollback_memory_base;
    if (!on) s.closed.store(true, std::memory_order_release);
}
#else
bool hit_mesh_beside(Ctx&) { return false; }
void hit_mesh_wait(Ctx&) {}
void hit_mesh_finish() {}
bool hit_mesh_thread(const Ctx&) { return false; }
void hit_mesh_window(Ctx&, bool) {}
#endif
