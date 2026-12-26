#pragma once
// The views of a frame on a second core, beside the game's logic (docs/spikes/V1-vita-cpu-and-translator.md, "Views beside the logic").
// The frame function 8003F674 first draws the views as the last frame left the world (8003A46C), then computes the next frame. Here both run at the same time. The worker has
// its own registers, guest stack and command stream. The game's thread waits for it (views_wait) before it changes what the views read; the entries are in game/entry_probe.h
// (views_wait_entry). What needs the game's thread stays there: the sound manager's update at the end of the views, draw-done, and the display lists that follow.
// UC_VIEWS_SPLIT=0 off (the default outside the console), 1 the same steps on one thread (the views run where the game's thread waits for them), 2 two threads (the default on the console). UC_VIEWS_CORE=<0..2>: the worker's core there, 2 if not set.
#if defined(UC_GX_STREAM) && !defined(UC_TRACE_MEM)
#include "os.h"
#include "../doorbell.h"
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
void hle_GXCopyDisp(Ctx&);
void gx_take_aim(); void gx_stream_wait_present();   // gx.cpp
void views_wait(Ctx&, uint32_t);
namespace views_split {
constexpr uint32_t kViews = 0x8003A46Cu, kParticles = 0x801CC230u, kDisplay = 0x80215CD8u, kTopLayer = 0x802160F8u, kCopy = 0x80285838u, kSoundUpdate = 0x8004A3CCu, kTimeStep = 0x804D331Cu, kView = 0x8043A720u;
using Time = std::chrono::steady_clock::time_point;
bool timing() { static const bool on = std::getenv("UC_VIEWS_TIME") != nullptr; return on; }
double since(Time start) { return timing() ? std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() : 0; }
Time now() { return timing() ? std::chrono::steady_clock::now() : Time{}; }
// The worker's steps, in the order of their commands: the particles of a frame and the top layer of its screen display (the last things its effects draw), the copy of the finished picture, the next frame's views.
struct Step { Ctx ctx{}; uint32_t entry = 0; };
struct Split {
    Step steps[16];             // a ring: posted counts the ones handed over, finished the ones done
    uint32_t posted = 0; std::atomic<uint32_t> finished{0};
    Step* views = nullptr;      // the views' step, if they have been handed over
    uint32_t world = 0;         // the object lists of the frame function
    uint32_t display = 0;       // posted after the screen display was handed over; 0: it was not, or it is done
    bool copied = false;        // the picture's copy is the worker's; the draw-done request after it is left out
    uc::GxStreamOut out;        // where its commands go: the command buffer
    const Ctx* game = nullptr;
    bool open = false;          // started and not waited for yet; the game's thread only
    uint32_t arcs = 0, arcs_step = 0;   // the update of the arcs that waits for the views: its object (0: none) and time step
    uint32_t particles = 0;     // frames that had their particles here (UC_VIEWS_TIME)
    std::atomic<uint32_t> own_effects{0};   // how often these views have drawn effects of their own (views_own_effects)
    uint32_t own_effects_before = 0;        // and the views before
    std::atomic<bool> wanted{false};        // the game's thread waits for the end of the views (UC_VIEWS_HOLD)
    uint32_t flags = 0;         // the library's state that views_copy_clear has to change after the views; 0: none
    bool drops = false;         // the views may drop a segment of an arc
    bool threaded = false;      // the worker draws this frame
    bool draw_done = false;     // the views have come to their draw-done
    uint8_t side[16384];        // the game's commands meanwhile
    Time began{}, woke{}, ended{}, opened{};   // UC_VIEWS_TIME
    double worked = 0, ahead = 0, read = 0, fence = 0;   // milliseconds in 60 frames: the particles' steps; from the particles to the views, on the game's thread; views_wait for the reader; the wait for draw-done
    std::exception_ptr error;
    uc::Doorbell bell; bool started = false;   // rung once for every step that is handed to the worker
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
    std::fprintf(stderr, "; particles %u: worker %.2f, game until the views %.2f, reader %.2f, draw-done %.2f\n", std::exchange(s.particles, 0),
        std::exchange(s.worked, 0) / 60, std::exchange(s.ahead, 0) / 60, std::exchange(s.read, 0) / 60, std::exchange(s.fence, 0) / 60); std::fill(sum, sum + 4, 0.0); frames = 0; who.clear();
}
void run(Split& s) {   // the next step
    const uint32_t index = s.finished.load(std::memory_order_relaxed);
    Step& step = s.steps[index & 15]; const Time start = now();
    if (step.entry == kViews) s.woke = now();
    try {
        if (s.error) {}
        else if (step.entry == kCopy) hle_GXCopyDisp(step.ctx);
        else { ppc::wr32(step.ctx, step.ctx.r[1], 0); call(step.ctx, step.entry, step.ctx.lr, step.ctx.r[3]); uc::gx_stream_publish(); }
    } catch (...) { s.error = std::current_exception(); }
    if (step.entry == kViews) s.ended = now(); else s.worked += since(start);
    s.finished.store(index + 1, std::memory_order_release);
}
void finish(Split& s) {   // every step handed over so far
    if (s.threaded) for (unsigned turns = 0; s.finished.load(std::memory_order_acquire) != s.posted;) model_split::pause(turns);
    else while (s.finished.load(std::memory_order_relaxed) != s.posted) run(s);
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
    for (;;) { s.bell.wait(); run(s); }
    return nullptr;
}
Step& prepare(Split& s, const Ctx& c, uint32_t entry) {
    Step& step = s.steps[s.posted & 15];
    step.ctx = c; step.ctx.r[1] = uc::kViewsStackTop - 16; step.ctx.gx = &s.out; step.ctx.poll_count = 0; step.entry = entry;
    return step;
}
void open(Split& s, Ctx& c, bool threaded) {   // from here on the command buffer is the worker's
    finish(s);
    uc::gx_stream_lend(s.out, s.side, sizeof s.side);
    s.game = &c; s.views = nullptr; s.copied = s.draw_done = false; s.open = true;
    s.threaded = threaded;
}
void post(Split& s) {
    if (!s.threaded) { ++s.posted; return; }
    if (!s.started) {
        uc::start_worker(thread, nullptr, "cannot start the views thread"); s.started = true;
    }
    ++s.posted; s.bell.ring();
}
// The camera computes its matrices when somebody asks for them. Afterwards both threads only read them.
uint32_t prepare_camera(Ctx& c, uint32_t view) {   // returns the camera
    c.r[1] = uc::kViewsStackTop - 0xF000; ppc::wr32(c, c.r[1], 0);   // the far end of the worker's stack: it may be drawing already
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

bool views_thread(const Ctx& c) { const auto& steps = views_split::state.steps; const auto at = reinterpret_cast<uintptr_t>(&c); return at >= reinterpret_cast<uintptr_t>(steps) && at < reinterpret_cast<uintptr_t>(steps + std::size(steps)); }
// Draw-done and the sound update of the views: the game's thread does them. The time step (801582C8) too: every part of the logic sets it again.
bool views_draw_done(Ctx& c) { if (!views_thread(c)) return false; views_split::state.draw_done = true; return true; }
// GXSetCopyClear, the colour and depth of the next clear. Its commands go behind those of the views, as all of the logic's. The rest is a flag of the library (no register was the last thing sent),
// which the views use and change: it is written when they are done. UC_VIEWS_CLEAR=0: the game's thread waits for the views instead.
bool views_copy_clear(Ctx& c) {
    using namespace views_split;
    Split& s = state;
    if (views_thread(c) || !s.open) return false;
    static const bool beside = [] { const char* text = std::getenv("UC_VIEWS_CLEAR"); return !text || text[0] != '0'; }();
    if (!beside || &c != s.game) { views_wait(c, 0x802855C8u); return false; }
    const uint32_t color = c.r[3], words[] = {0x4F000000u | ppc::rd8(c, color + 3) << 8 | ppc::rd8(c, color), 0x50000000u | ppc::rd8(c, color + 1) << 8 | ppc::rd8(c, color + 2), 0x51000000u | (c.r[4] & 0xFFFFFFu)};
    for (const uint32_t word : words) { uc::gx_stream_write(*c.gx, 1, 0x61); uc::gx_stream_write(*c.gx, 4, word); }
    c.r[3] = ppc::rd32(c, c.r[2] - 8968); s.flags = c.r[3] + 2;
    return true;
}
void views_wait(Ctx& c, uint32_t at) {
    using namespace views_split;
    Split& s = state;
    if (views_thread(c) || !s.open) return;
    if (&c != s.game) throw std::logic_error("another guest thread changes what the views read");
    s.open = false; s.wanted = true; const Time asked = now();
    finish(s);
    if (timing() && s.views) measure(s, at, asked);
    struct Flags { Ctx& c; Split& s; ~Flags() { if (s.flags) ppc::wr16(c, std::exchange(s.flags, 0), 0); } } flags{c, s};
    if (s.error) std::rethrow_exception(std::exchange(s.error, nullptr));
    const Time caught_up = now();
    if (s.copied) gx_stream_wait_present();   // the game waited here for draw-done before it changed anything the picture is made of
    s.read += since(caught_up); s.copied = false;
    if (!s.views) {
        if (timing()) std::fprintf(stderr, "[views] nothing beside the particles: %08X\n", at);
        const uint8_t* const end = uc::gx_stream_return();
        for (const uint8_t* p = s.side; p < end; ++p) uc::gx_stream_write(1, *p);
        return;
    }
    Ctx& drawn = s.views->ctx;
    if (!s.draw_done) throw std::logic_error("the views have no draw-done");
    static Ctx kept; kept = c;
    const uint8_t* const logic = uc::gx_stream_return();
    for (int i = 13; i < 32; ++i) c.r[i] = drawn.r[i];
    c.r[1] = uc::kViewsStackTop - 16; ppc::wr32(c, c.r[1], 0);
    c.lr = 0x8003A678u; hle_GXSetDrawDone(c);
    lists(c);
    for (const uint8_t* p = s.side; p < logic; ++p) uc::gx_stream_write(1, *p);
    const auto polls = c.poll_count + drawn.poll_count; const auto memory = c.mem; const auto depth = c.native_depth;
    c = kept; c.poll_count = polls; c.mem = memory; c.native_depth = depth;
    if (s.arcs) {
        const uint32_t step = ppc::rd32(c, kTimeStep);
        ppc::wr32(c, kTimeStep, s.arcs_step); call(c, 0x8015FE34u, 0x801AEEC0u, std::exchange(s.arcs, 0)); ppc::wr32(c, kTimeStep, step);
        const auto later = c.poll_count; c = kept; c.poll_count = later;
    }
}
// Waits for the steps before the views, which make the last picture, and until the reader has everything the picture is made of. The views go on. UC_VIEWS_PICTURE=0: waits for the views too.
void views_wait_picture(Ctx& c, uint32_t at) {
    using namespace views_split;
    Split& s = state;
    if (views_thread(c) || !s.open) return;
    static const bool on = [] { const char* text = std::getenv("UC_VIEWS_PICTURE"); return !text || text[0] != '0'; }();
    if (!on || !s.views || &c != s.game) { views_wait(c, at); return; }
    const uint32_t before = s.posted - 1;   // the views are the last step
    const auto due = [&] { return int32_t(s.finished.load(std::memory_order_acquire) - before) < 0; };
    if (s.threaded) for (unsigned turns = 0; due();) model_split::pause(turns);
    else while (due()) run(s);
    if (s.error || !s.copied) return;   // an error is thrown by views_wait
    const Time asked = now(); gx_stream_wait_present(); s.read += since(asked); s.copied = false;
}
// The views draw some effects themselves: one object of the scene calls 800AA140 for its layer, which also gives them their colour. Nothing after it in the views looks at an effect.
// UC_VIEWS_HOLD=1 (test, two threads): the views stop behind it until the game's thread waits for them, so that a wait that is missing shows.
bool views_own_effects(Ctx& c) {
    using namespace views_split;
    Split& s = state;
    static bool inside = false;   // the views' thread only
    if (!views_thread(c) || !s.views || &c != &s.views->ctx || inside) return false;
    struct Inside { Inside() { inside = true; } ~Inside() { inside = false; } };
    { Inside here; uc::call_translated(c, 0x800AA140u); }
    s.own_effects.fetch_add(1, std::memory_order_release);
    static const bool hold = std::getenv("UC_VIEWS_HOLD") != nullptr;
    if (hold && s.threaded) for (unsigned turns = 0; !s.wanted;) model_split::pause(turns);
    return true;
}
// 803455E0 gives the effect manager, and its callers go on to make, change or remove effects: the views must have drawn theirs. They do it once in a frame; if it was another number of times in the frame before, the whole views are waited for. UC_VIEWS_EFFECTS=0: always.
void views_wait_effects(Ctx& c) {
    using namespace views_split;
    constexpr uint32_t kMove = 0x803455E0u;
    Split& s = state;
    if (views_thread(c) || !s.open) return;
    static const bool on = [] { const char* text = std::getenv("UC_VIEWS_EFFECTS"); return !text || text[0] != '0'; }();
    if (!on || !s.views || &c != s.game || !s.threaded || s.own_effects_before != 1) { views_wait(c, kMove); return; }
    views_wait_picture(c, kMove);
    for (unsigned turns = 0; s.open && !s.own_effects.load(std::memory_order_acquire) && s.finished.load(std::memory_order_acquire) != s.posted;) model_split::pause(turns);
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
// What 8003D2F4 is going to draw: true if it is the effects of a level and the top layer, in this order, and nothing else.
bool views_level_only(Ctx& c, uint32_t world) {
    static constexpr uint32_t kDraws[] = {0x80066A9Cu, views_split::kTopLayer};
    unsigned found = 0;
    for (uint32_t i = 0; i < 64; ++i) for (uint32_t o = ppc::rd32(c, world + 4 * i + 4); o; o = ppc::rd32(c, o + 24)) {
        if (ppc::rd32(c, o + 4) || ppc::rd32(c, o) == 1) continue;
        if (found == 2 || ppc::rd32(c, ppc::rd32(c, o + 292) + 16) != kDraws[found]) return false;
        ++found;
    }
    return found == 2;
}
// The parts of the effects 80066A9C, in their order. From one of them on the worker draws them, and the game goes on with the end of the frame and the next one's logic.
bool views_effects(Ctx& c, uint32_t at) {
    using namespace views_split;
    Split& s = state;
    static constexpr std::pair<uint32_t, uint32_t> kParts[] = {{0x8003A900u, 0x8003F818u}, {0x800F323Cu, 0x80066AF0u}, {0x801AEF8Cu, 0x80066AFCu}, {0x800503D0u, 0x80066B04u}, {kDisplay, 0x80066B08u}, {kParticles, 0x80066B0Cu}};   // function, return address
    static const bool on = [] { const char* text = std::getenv("UC_PARTICLES_SPLIT"); return !text || std::atoi(text) != 0; }();   // UC_PARTICLES_SPLIT=0: only the views
#ifdef __vita__
    constexpr int kFirst = -1;   // everything from the skinning matrices on: 2.0 to 3.4 ms a frame less on a Vita TV (docs/spikes/V2-vita-renderer.md)
#else
    constexpr int kFirst = 4;
#endif
    static const int from = [] { const char* text = std::getenv("UC_EFFECTS_FROM"); return text ? std::atoi(text) : kFirst; }();   // the first part, -1 to 4
    if (!on || !mode() || views_thread(c)) return false;
    const int part = int(std::find_if(std::begin(kParts), std::end(kParts), [&](const auto& p) { return p.first == at; }) - std::begin(kParts)) - 1;
    if (part < from || c.lr != kParts[part + 1].second) return false;
    if (part < 0 && !views_level_only(c, s.world)) return false;
    if (!s.open) {
        if (uc::gx_stream_out.list || uc::rollback_memory_base) return false;
        if (ppc::rd32(c, kTimeStep) != ppc::rd32(c, kTimeStep + 4)) return false;   // slow motion, see settled()
        // A running fade (two at +136 and +1128 of 8044A8E8, running: +32; a third kind if +23 is set) or a timed filter (its length +1496) moves on when it is drawn, and the input and the scripts look at it.
        constexpr uint32_t kFilters = 0x8044A8E8u;
        if (ppc::rd8(c, kFilters + 136 + 32) || ppc::rd8(c, kFilters + 1128 + 32) || ppc::rd8(c, kFilters + 23) || ppc::rd32(c, kFilters + 1496)) return false;
        static Ctx look; look = c; prepare_camera(look, kView);
        // The particles publish the camera (8013D35C), and the input aims with it at the end of the frame: the same values now.
        const uint32_t slot = look.r[1] + 16;
        for (const auto& [get, to] : {std::pair{0x8037D32Cu, 0x8044B4E0u}, {0x8037D38Cu, 0x8044B510u}, {0x8037CE54u, 0x8044B590u}}) { look.r[4] = to; call(look, get, 0x8013D3D8u, slot); }
        open(s, c, mode() == 2); s.opened = now();
    } else if (s.views || s.copied || c.gx->at != s.side) { views_wait(c, at); return false; }   // something was drawn between two parts
    s.particles += at == kParticles;
    prepare(s, c, at); post(s);
    if (at == kDisplay) s.display = s.posted;
    return true;
}
bool views_top_layer(Ctx& c) {   // 802160F8, after the particles
    using namespace views_split;
    Split& s = state;
    if (views_thread(c) || !s.open) return false;
    if (s.views || s.copied || c.lr != 0x8003D348u || c.gx->at != s.side) { views_wait(c, kTopLayer); return false; }
    prepare(s, c, kTopLayer); post(s);
    return true;
}
// The end of the frame (8003A6AC) copies the picture and waits for draw-done. The copy follows the particles on the worker; the wait is made in views_wait.
bool views_copy(Ctx& c) {
    using namespace views_split;
    Split& s = state;
    if (views_thread(c) || !s.open) return false;
    if (c.lr != 0x8003A6ECu || c.gx->at != s.side) { views_wait(c, kCopy); return false; }   // something was drawn after the particles
    gx_take_aim(); prepare(s, c, kCopy); post(s); s.copied = true;
    return true;
}
bool views_no_draw_done(Ctx& c) {   // GXDrawDone
    using namespace views_split;
    if (views_thread(c) || !state.open) return false;
    if (state.copied && !state.views && c.lr == 0x8003A6F0u) return true;
    views_wait(c, 0x80284990u); return false;
}
// 8003C6C4 reads the controllers at the end of the frame and moves the sight, which the screen display draws: the display's step comes first.
void views_before_input(Ctx& c) {
    using namespace views_split;
    Split& s = state;
    if (!s.display || views_thread(c)) return;
    const auto due = [&] { return int32_t(s.finished.load(std::memory_order_acquire) - s.display) < 0; };
    if (s.threaded) for (unsigned turns = 0; due();) model_split::pause(turns);
    else while (due()) run(s);
    s.display = 0;
}
// 80158208 sets the time step from the retraces of the last frame (r3, at most 5). The particles read it: when it changes, they come first. One retrace is
// a measured step (game_pacing.cpp), which always changes.
void views_new_step(Ctx& c) {
    if (!views_split::state.open || views_thread(c)) return;
    if (const uint32_t frames = std::min(c.r[3], 5u); frames == 1 || frames != ppc::rd32(c, views_split::kTimeStep + 32)) views_wait(c, 0x80158208u);
}
bool views_timing() { return views_split::timing() && views_split::state.open; }
void views_fence(double ms) { views_split::state.fence += ms; }
// The replay compares the memory at some retraces: the worker's steps of this moment belong to it.
void views_finish() { views_split::finish(views_split::state); }
void views_stop() { if (views_split::state.threaded) views_finish(); }   // the program ends: the worker may still be drawing
bool vita_frame(Ctx& c) {   // 8003F674; its caller, the loop 8003F600, has set r13 and r19 to r31
    using namespace views_split;
    if (!mode() || uc::rollback_memory_base || uc::gx_stream_out.list) return false;
    Split& s = state;
    if (s.open && s.views) throw std::logic_error("the frame function was entered twice");
    const uint32_t clock = c.r[22] - 22884, pads = c.r[20] - 22504, world = c.r[21] + 4344, view = c.r[25] - 22752;
    if (view != kView) throw std::logic_error("the views are elsewhere");
    s.world = world;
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
    static Ctx look; look = c; const uint32_t camera = prepare_camera(look, view);
    const bool beside = settled(c, view, camera);
    s.drops = arc_drops(c);
    if (!s.open) open(s, c, beside && mode() == 2); else s.ahead += since(s.opened);
    s.own_effects_before = s.own_effects.exchange(0); s.wanted = false;
    s.views = &prepare(s, c, kViews); s.views->ctx.r[3] = view; s.views->ctx.lr = 0x8003F6BCu; s.began = now();
    post(s);
    if (!beside) views_wait(c, 1);

    for (uint32_t i = 0; i < 4; ++i) { c.r[4] = i; c.r[5] = 0; call(c, 0x8003C7AC, 0x8003F7C4, pads); if (i < 3) ppc::poll(c); }
    for (uint32_t i = 0; i < 2; ++i) { c.r[4] = i; c.r[5] = 1; call(c, 0x8003C7AC, 0x8003F7E4, pads); if (i < 1) ppc::poll(c); }
    call(c, 0x8003D380, 0x8003F7F8, world);
    physics_setup();
    call(c, 0x8003D1AC, 0x8003F800, world);
    views_wait(c, 0);
    call(c, 0x8003A864, 0x8003F808, view);
    hit_mesh_window(c, true);
    call(c, 0x8003D250, 0x8003F810, world);
    hit_mesh_window(c, false);
    call(c, 0x8003A900, 0x8003F818, view);
    call(c, 0x8003D2F4, 0x8003F820, world);
    call(c, 0x8003A6AC, 0x8003F828, view);
    ppc::wr32(c, world, c.r[3]);
    hle_GameLoop(c);
    return true;
}
#else   // the desktop's own graphics front end, and the memory tracer: the views stay on the game's thread
bool views_thread(const Ctx&) { return false; }
void views_finish() {}
void views_stop() {}
bool views_draw_done(Ctx&) { return false; }
bool views_copy(Ctx&) { return false; }
bool views_no_draw_done(Ctx&) { return false; }
bool views_timing() { return false; }
void views_fence(double) {}
#endif
