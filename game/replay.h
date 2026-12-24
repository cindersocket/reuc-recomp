#pragma once
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>

namespace gx { struct FramePacket; }
namespace uc {
struct ReplayOptions {
    std::filesystem::path data, demo, saves;   // data: the disc's DATA folder (sys/main.dol, sys/boot.bin, files/)
    uint64_t stop_retrace = 0;                 // 0: until the game ends
    size_t guest_stack = 1u << 20;             // host stack of each guest thread
    size_t texture_budget = 32u << 20;
    int stall_seconds = 60;
    std::FILE* digest = nullptr;               // one line for each frame (what a renderer sees) and, each game second, for guest memory; the file stays the caller's
    std::FILE* packets = nullptr;              // the full contents of the frames [packets_from, packets_to), for tools/packet_compare
    uint64_t packets_from = 0, packets_to = 0;
    std::FILE* frames = nullptr;               // the frames [frames_from, frames_to) for a renderer to draw (tools/frame_view)
    uint64_t frames_from = 0, frames_to = 0;
    std::function<void(const gx::FramePacket&)> on_packet;   // a renderer: every packet in order, on the thread that takes the frames; the game waits when it falls behind
    int patience_ms = 60000;   // how long the scheduler waits for a result of another thread before it calls that a deadlock. A renderer that compiles a scene's programs needs more
    std::function<void()> on_retrace;          // on the guest's thread, for a profiler
    std::function<void(int)> on_thread_start; // on each guest thread, with its number (1: the main thread), before its first instruction
    std::function<void()> on_stop;             // on a guest thread, when the stop retrace is reached and before the threads end
    std::function<void(const char*)> on_end_step;   // each step of the way out, before it starts: shows where an end that hangs stands
};
struct ReplayMark {   // one game second (60 retraces)
    uint64_t retrace = 0, frames = 0, draws = 0;
    double wall_ms = 0;    // real time it took
    double guest_ms = 0;   // of that, some guest thread was running
    double main_ms = 0;    // of that, the game's main thread
};
inline std::string replay_line(const ReplayMark& m) {
    char text[160];
    const double frames = m.frames ? double(m.frames) : 1;
    std::snprintf(text, sizeof text, "retrace %llu frames %llu draws/frame %.0f ms/frame: wall %.2f guest %.2f main %.2f", (unsigned long long)m.retrace,
                  (unsigned long long)m.frames, double(m.draws) / frames, m.wall_ms / frames, m.guest_ms / frames, m.main_ms / frames);
    return text;
}
// Runs the game from boot; `on_mark` is called on the guest's thread once per game second. 0: the stop retrace or the end was reached; 4: the game stopped advancing.
int replay_run(const ReplayOptions& options, const std::function<void(const ReplayMark&)>& on_mark);
}
