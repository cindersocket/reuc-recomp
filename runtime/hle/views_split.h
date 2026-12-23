#pragma once
// The views of a frame on a second core, beside the game's logic (docs/spikes/V1-vita-cpu-and-translator.md, "Views beside the logic").
// The frame function 8003F674 first draws the views as the last frame left the world (8003A46C), then computes the next frame. Here both run at the same time. The worker has
// its own registers, guest stack and command stream. The game's thread waits for it (views_wait) before it changes what the views read; the entries are in game/entry_probe.h
// (views_wait_entry). What needs the game's thread stays there: the sound manager's update at the end of the views, draw-done, and the display lists that follow.
// UC_VIEWS_SPLIT=0 off (the default outside the console), 1 the same steps on one thread (the views run where the game's thread waits for them), 2 two threads (the default on the console). UC_VIEWS_CORE=<0..2>: the worker's core there, 2 if not set.
#if defined(UC_GX_STREAM) && !defined(UC_TRACE_MEM)
#include "os.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <chrono>
#include <utility>
#include <vector>
void hle_GXStreamBeginList(Ctx&);
void hle_GXStreamEndList(Ctx&);
void hle_GXSetDrawDone(Ctx&);
void hle_GameLoop(Ctx&);
namespace views_split {
constexpr uint32_t kViews = 0x8003A46Cu, kSoundUpdate = 0x8004A3CCu, kTimeStep = 0x804D331Cu;
using Time = std::chrono::steady_clock::time_point;
bool timing() { static const bool on = std::getenv("UC_VIEWS_TIME") != nullptr; return on; }
Time now() { return timing() ? std::chrono::steady_clock::now() : Time{}; }
struct Split {
    Ctx ctx{};                  // the worker's registers
    uc::GxStreamOut out;        // where its commands go: the command buffer
    const Ctx* game = nullptr;
    bool open = false;          // started and not waited for yet; the game's thread only
    uint32_t arcs = 0, arcs_step = 0;   // the update of the arcs that waits for the views: its object (0: none) and time step
    uint32_t polls = 0;         // of ctx at the start
    bool drops = false;         // the views may drop a segment of an arc
    bool threaded = false;      // the worker draws this frame
    bool draw_done = false;     // the views have come to their draw-done
    uint8_t side[4096];         // the logic's commands meanwhile
    Time began{}, woke{}, ended{};   // UC_VIEWS_TIME
    std::atomic<bool> busy{false}; std::exception_ptr error;
    std::mutex mutex; std::condition_variable wake; uint64_t posted = 0; bool started = false;
};
Split& state = *new Split;   // never destroyed, as model_split::state
#ifdef __vita__
constexpr int kDefault = 2;
#else
constexpr int kDefault = 0;
#endif
int mode() { static const int value = [] { const char* text = std::getenv("UC_VIEWS_SPLIT"); return text ? std::atoi(text) : kDefault; }(); return value; }
void call(Ctx& c, uint32_t address, uint32_t back, uint32_t r3) { c.r[3] = r3; c.lr = back; uc::call_indirect(c, address); }
// UC_VIEWS_TIME=1: every 60 frames the mean milliseconds from the start to: the worker's first step, its end, the game's thread asking for it; the wait; and who asked how often.
void measure(Split& s, uint32_t at, Time asked) {
    static double sum[4]; static int frames = 0; static std::vector<std::pair<uint32_t, int>> who;
    const auto ms = [](auto d) { return std::chrono::duration<double, std::milli>(d).count(); };
    sum[0] += ms(s.woke - s.began); sum[1] += ms(s.ended - s.began); sum[2] += ms(asked - s.began); sum[3] += std::max(0.0, ms(now() - asked));
    auto it = std::find_if(who.begin(), who.end(), [&](const auto& w) { return w.first == at; });
    if (it == who.end()) who.push_back({at, 1}); else ++it->second;
    if (++frames < 60) return;
    std::fprintf(stderr, "[views] first step %.2f end %.2f asked %.2f wait %.2f:", sum[0] / 60, sum[1] / 60, sum[2] / 60, sum[3] / 60);
    for (const auto& w : who) std::fprintf(stderr, " %08X x%d", w.first, w.second);
    std::fprintf(stderr, "\n"); std::fill(sum, sum + 4, 0.0); frames = 0; who.clear();
}
void draw(Split& s) {
    s.woke = now();
    try { call(s.ctx, kViews, 0x8003F6BCu, s.ctx.r[25] - 22752); uc::gx_stream_publish(); }
    catch (...) { s.error = std::current_exception(); }
    s.ended = now(); s.busy.store(false, std::memory_order_release);
}
void* thread(void*) {
    Split& s = state;
#ifdef __vita__
    const char* const text = std::getenv("UC_VIEWS_CORE");
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), uc::vita_core_mask(text && text[0] >= '0' && text[0] <= '2' ? text[0] - '0' : 2));
#endif
#ifdef UC_MODEL_AUDIT
    uc::model_thread = true;
#endif
    for (uint64_t seen = 0;;) {
        { std::unique_lock lock(s.mutex); s.wake.wait(lock, [&] { return s.posted != seen; }); seen = s.posted; }
        draw(s);
    }
    return nullptr;
}
void start(Split& s) {
    if (!s.started) {
        pthread_attr_t attributes; pthread_attr_init(&attributes); pthread_attr_setstacksize(&attributes, 1 << 20);
#ifdef __APPLE__
        pthread_attr_set_qos_class_np(&attributes, QOS_CLASS_USER_INTERACTIVE, 0);
#endif
        pthread_t id;
        if (pthread_create(&id, &attributes, thread, nullptr)) throw std::runtime_error("cannot start the views thread");
        pthread_attr_destroy(&attributes); pthread_detach(id); s.started = true;
    }
    { std::lock_guard lock(s.mutex); ++s.posted; }
    s.wake.notify_one();
}
// The camera computes its matrices when somebody asks for them. Afterwards both threads only read them.
uint32_t prepare_camera(Ctx& c, uint32_t view) {   // returns the camera
    c.r[1] = uc::kViewsStackTop - 256; ppc::wr32(c, c.r[1], 0);
    const uint32_t slot = c.r[1] + 16, matrix = slot + 16;
    call(c, 0x80381A54u, 0x8003A4E0u, ppc::rd32(c, view + 4));
    const uint32_t camera = c.r[3]; ppc::wr32(c, slot, camera);
    for (uint32_t get : {0x8037D32Cu, 0x8037D38Cu}) { c.r[4] = matrix; call(c, get, 0x8003CFC8u, slot); }
    return camera;
}
// The logic reads values that the views set again every frame: the time step, the picture's size and the camera's viewport. Beside each other they may only
// run when the views set what is there already. In slow motion, or in the first frame of another picture, they do not, and the views run first as they always did.
bool settled(Ctx& c, uint32_t view, uint32_t camera) {
    if (ppc::rd32(c, kTimeStep) != ppc::rd32(c, kTimeStep + 4)) return false;
    for (uint32_t at = 0; at < 60; at += 4) if (ppc::rd32(c, view + 8 + at) != ppc::rd32(c, 0x806A54F4u + at)) return false;
    const uint32_t width = ppc::rd16(c, view + 12), height = ppc::rd16(c, view + 14);
    const auto bits = [](uint32_t value) { return std::bit_cast<uint32_t>(float(value)); };
    return ppc::rd32(c, camera + 220) == bits(0) && ppc::rd32(c, camera + 224) == bits(0) && ppc::rd32(c, camera + 228) == bits(width) && ppc::rd32(c, camera + 232) == bits(height)
        && ppc::rd32(c, camera + 252) == width && ppc::rd32(c, camera + 256) == height;
}
// The views drop the segments of an arc that are marked or folded back (8015CDC0: two neighbouring edges whose directions have a product below a limit).
// True if they may drop one: never false when they do, with some room for the rounding. Nothing moves the arcs before the views are done.
bool arc_drops(Ctx& c) {
    const auto number = [&](uint32_t at) { return std::bit_cast<float>(ppc::rd32(c, at)); };
    const float limit = number(c.r[2] - 25184) + 0.001f, shortest = number(c.r[2] - 25220) * 0.99f;
    uint32_t corner[8]; for (uint32_t i = 0; i < 8; ++i) corner[i] = ppc::rd32(c, 0x803DE830u + 4 * i) * 12;
    for (uint32_t arc = ppc::rd32(c, 0x804D33ACu); arc; arc = ppc::rd32(c, arc + 608)) {
        for (uint32_t segment = ppc::rd32(c, arc + 856); segment; segment = ppc::rd32(c, segment + 120)) {
            if (ppc::rd8(c, segment + 124)) return true;
            float edge[4][3], length[4];
            for (uint32_t i = 0; i < 4; ++i) {
                for (uint32_t k = 0; k < 3; ++k) edge[i][k] = number(segment + corner[2 * i] + 4 * k) - number(segment + corner[2 * i + 1] + 4 * k);
                length[i] = edge[i][0] * edge[i][0] + edge[i][1] * edge[i][1] + edge[i][2] * edge[i][2];
            }
            for (uint32_t i = 0; i < 4; ++i) {
                const uint32_t j = (i + 1) & 3;
                if (length[i] < shortest || length[j] < shortest) continue;
                const float product = edge[i][0] * edge[j][0] + edge[i][1] * edge[j][1] + edge[i][2] * edge[j][2];
                if (!(product > limit * std::sqrt(length[i] * length[j]))) return true;
            }
        }
    }
    return false;
}
// 8003F6BC to 8003F7AC: what the frame function does with its display lists after the views; r13 and r19 to r31 as the loop 8003F600 set them
void lists(Ctx& c) {
    const uint32_t s = c.r[26], zero = c.r[27];
    if (!ppc::rd8(c, s + 28)) {
        const uint32_t p = ppc::rd32(c, s + 12);
        if (!ppc::rd32(c, p)) ppc::wr32(c, p, ppc::rd32(c, s + 16)); else ppc::wr32(c, ppc::rd32(c, p + 4) + 4, ppc::rd32(c, s + 16));
        ppc::wr32(c, ppc::rd32(c, s + 12) + 4, ppc::rd32(c, s + 16));
        for (uint32_t at : {0u, 8u, 4u}) ppc::wr32(c, ppc::rd32(c, s + 16) + at, zero);
        const uint32_t half = uint32_t(int32_t(int8_t(ppc::rd8(c, s + 44)))) << 2, begin = ppc::rd32(c, s + 16) + 32;
        c.r[4] = ppc::rd32(c, s + 40) - (begin - ppc::rd32(c, s + half + 20)); c.r[3] = begin; c.r[5] = begin - 32; c.lr = 0x8003F740;
        hle_GXStreamBeginList(c);
        ppc::wr32(c, s + 32, zero);
    }
    if (!ppc::rd8(c, c.r[13] - 27744)) {
        call(c, 0x8013CA64, 0x8003F758, c.r[28] - 24128);
        c.r[4] = c.r[29] - 13564; c.r[5] = c.r[30] - 24140; call(c, 0x802895A4, 0x8003F768, c.r[28] - 24128);
        ppc::wr8(c, c.r[13] - 27744, uint8_t(c.r[31]));
    }
    call(c, 0x8013D7F8, 0x8003F774, c.r[28] - 24128);
    if (!ppc::rd8(c, s + 28)) {
        c.lr = 0x8003F784; hle_GXStreamEndList(c);
        const uint32_t length = c.r[3], entry = ppc::rd32(c, ppc::rd32(c, s + 12) + (ppc::rd32(c, s + 32) << 3) + 4);
        ppc::wr32(c, entry + 8, length);
        const uint32_t next = length + ppc::rd32(c, s + 16) + 32;
        ppc::wr32(c, s + 32, c.r[19]); ppc::wr32(c, s + 16, next);
    }
}
}   // namespace views_split

bool views_thread(const Ctx& c) { return &c == &views_split::state.ctx; }
// Draw-done and the sound update of the views: the game's thread does them. The time step (801582C8) too: every part of the logic sets it again.
bool views_draw_done(Ctx& c) { if (!views_thread(c)) return false; views_split::state.draw_done = true; return true; }
void views_wait(Ctx& c, uint32_t at) {
    using namespace views_split;
    Split& s = state;
    if (views_thread(c) || !s.open) return;
    if (&c != s.game) throw std::logic_error("another guest thread changes what the views read");
    s.open = false; const Time asked = now();
    if (s.threaded) for (unsigned turns = 0; s.busy.load(std::memory_order_acquire);) model_split::pause(turns);
    else draw(s);
    if (timing()) measure(s, at, asked);
    if (s.error) std::rethrow_exception(std::exchange(s.error, nullptr));
    if (!s.draw_done) throw std::logic_error("the views have no draw-done");
    static Ctx kept; kept = c;
    const uint8_t* const logic = uc::gx_stream_return();
    for (int i = 13; i < 32; ++i) c.r[i] = s.ctx.r[i];
    c.r[1] = uc::kViewsStackTop - 16; ppc::wr32(c, c.r[1], 0);
    c.lr = 0x8003A678u; hle_GXSetDrawDone(c);
    lists(c);
    for (const uint8_t* p = s.side; p < logic; ++p) uc::gx_stream_write(1, *p);
    const auto polls = c.poll_count + (s.ctx.poll_count - s.polls); const auto memory = c.mem; const auto depth = c.native_depth;
    c = kept; c.poll_count = polls; c.mem = memory; c.native_depth = depth;
    if (s.arcs) {
        const uint32_t step = ppc::rd32(c, kTimeStep);
        ppc::wr32(c, kTimeStep, s.arcs_step); call(c, 0x8015FE34u, 0x801AEEC0u, std::exchange(s.arcs, 0)); ppc::wr32(c, kTimeStep, step);
        const auto later = c.poll_count; c = kept; c.poll_count = later;
    }
}
// 8015FE34 moves the arcs, which the views draw late, and nothing in the logic needs the result: it runs as soon as the views are done.
bool views_arcs(Ctx& c) {
    using namespace views_split;
    Split& s = state;
    if (!s.open) return false;
    if (s.arcs) { views_wait(c, 0x8015FE34u); return false; }
    s.arcs = c.r[3]; s.arcs_step = ppc::rd32(c, kTimeStep);
    return true;
}
// The logic reads something that the views change, or changes something that they read, only in some of its calls.
void views_read(Ctx& c, uint32_t at) {
    using namespace views_split;
    if (views_thread(c) || !state.open) return;
    bool wait = false;
    if (at == 0x8015F27Cu) wait = state.drops;   // the hit test of the arcs: the views drop their segments
    else if (at == 0x801218B0u) wait = c.lr == 0x800F2FBCu || c.lr == 0x800F315Cu;   // 800F2B00 shows an effect
    else if (c.lr == 0x800F2EB4u || c.lr == 0x800F3048u)   // 800F2B00 clears bit 29 of a material's flags, which hides an effect; mostly it is clear
        wait = ppc::rd32(c, ppc::rd32(c, ppc::rd32(c, c.r[13] - 27768) + 4) + c.r[4] * 68) & 4;
    if (wait) views_wait(c, at);
}
bool vita_frame(Ctx& c) {   // 8003F674; its caller, the loop 8003F600, has set r13 and r19 to r31
    using namespace views_split;
    if (!mode() || uc::rollback_memory_base || uc::gx_stream_out.list) return false;
    Split& s = state;
    if (s.open) throw std::logic_error("the frame function was entered twice");
    const uint32_t clock = c.r[22] - 22884, pads = c.r[20] - 22504, world = c.r[21] + 4344, view = c.r[25] - 22752;
    c.r[4] = 4; call(c, 0x80029CF4, 0x8003F67C, clock);
    const uint32_t first = c.r[3];
    call(c, 0x800A8108, 0x8003F688, c.r[23] - 8088);
    const uint32_t sum = c.r[3] + first;
    call(c, 0x80029E88, 0x8003F694, clock);
    const uint32_t rest = c.r[3] - sum;
    c.r[4] = sum; call(c, 0x80029E7C, 0x8003F6A4, clock);
    c.r[4] = c.r[3]; c.r[5] = rest; call(c, 0x801FF840, 0x8003F6B4, c.r[24] + 29780);
    call(c, kSoundUpdate, 0x8003A684, 0x8045D4F0u);

    call(c, 0x801582C8u, 0x8003A4ACu, 0x804D3318u);   // the time step of the views
    s.ctx = c; const uint32_t camera = prepare_camera(s.ctx, view);
    s.ctx.r[1] = uc::kViewsStackTop - 16; ppc::wr32(s.ctx, s.ctx.r[1], 0);
    uc::gx_stream_lend(s.out, s.side, sizeof s.side); s.ctx.gx = &s.out; s.polls = s.ctx.poll_count;
    s.game = &c; s.draw_done = false; s.open = true; s.began = now();
    const bool beside = settled(c, view, camera);
    s.threaded = beside && mode() == 2; s.drops = arc_drops(c);
    if (s.threaded) { s.busy.store(true, std::memory_order_relaxed); start(s); }
    if (!beside) views_wait(c, 1);

    for (uint32_t i = 0; i < 4; ++i) { c.r[4] = i; c.r[5] = 0; call(c, 0x8003C7AC, 0x8003F7C4, pads); if (i < 3) ppc::poll(c); }
    for (uint32_t i = 0; i < 2; ++i) { c.r[4] = i; c.r[5] = 1; call(c, 0x8003C7AC, 0x8003F7E4, pads); if (i < 1) ppc::poll(c); }
    call(c, 0x8003D380, 0x8003F7F8, world);
    call(c, 0x8003D1AC, 0x8003F800, world);
    views_wait(c, 0);
    call(c, 0x8003A864, 0x8003F808, view);
    call(c, 0x8003D250, 0x8003F810, world);
    call(c, 0x8003A900, 0x8003F818, view);
    call(c, 0x8003D2F4, 0x8003F820, world);
    call(c, 0x8003A6AC, 0x8003F828, view);
    ppc::wr32(c, world, c.r[3]);
    hle_GameLoop(c);
    return true;
}
#endif
