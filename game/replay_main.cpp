// uc_replay: the whole game without a window, sound or renderer, driven by a recorded input demo as fast as the CPU can run it. It answers "how long does a game
// frame take on this machine" and "does the translated game work here" before a platform has a renderer: the PS Vita's first program (vita/), also built on macOS
// so that the same code is tested there. Guest work is that of `uc --deterministic --demo-play`; finished frames go to a thread that drops them.
//   uc_replay <data folder> <demo> <save folder> [stop retrace] [--digest <file>] [--packets <file> <first frame> <end frame>]
#include "replay.h"
#include "ax_audio.h"
#include "clock.h"
#include "dispatch.h"
#include "dol.h"
#include "dvdfs.h"
#include "fatal.h"
#include "game_input.h"
#include "game_language.h"
#include "game_pacing.h"
#include "gx_packet_digest.h"
#include "../tools/frame_view/frame_file.h"
#include "../tools/frame_view/stream_file.h"
#include "guest_mem.h"
#include "hle/gx.h"
#include "hle/os.h"
#include "hle/save.h"
#include "intro.h"
#include "lowmem.h"
#include "mmio.h"
#include "native_input.h"
#include "prompt_hooks.h"
#include "savefs.h"
#include "sched.h"
#include "test_state.h"
#include "vi.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <thread>

extern const uc::FnEntry uc_functions[];
extern const size_t uc_function_count;
extern const uint32_t uc_text_begin, uc_text_end;

#ifdef UC_VITA_CODE
void views_finish();   // runtime/hle/views_split.h
void physics_finish();   // runtime/hle/physics_split.h
void hit_mesh_finish();   // runtime/hle/hit_mesh_split.h
#endif
namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
double ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

std::vector<uint8_t> slurp(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) uc::fatal("cannot open %s", path.string().c_str());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
struct FifoSink : uc::MmioDevice {
    uint32_t read(uint32_t, int) override { return 0; }
    void write(uint32_t, int size, uint32_t value) override { uc::gx_fifo_write(size, value); }
};
FifoSink g_fifo;
std::vector<std::unique_ptr<uc::RegFile>> g_regs;
void map_regs(uint32_t base, uint32_t size, const char* name, uint32_t mirror = 0) {
    g_regs.push_back(std::make_unique<uc::RegFile>(size));
    uc::mmio_bus().map(base, size, g_regs.back().get(), name);
    if (mirror) uc::mmio_bus().map(mirror, size, g_regs.back().get(), std::string(name) + " (mirror)");
}
void map_hardware() {   // the register blocks of game/uc_main.cpp
    map_regs(0xCC000000, 0x80, "CP"); map_regs(0xCC001000, 0x100, "PE"); map_regs(0xCC002000, 0x100, "VI"); map_regs(0xCC003000, 0x100, "PI");
    map_regs(0xCC004000, 0x100, "MI"); map_regs(0xCC005000, 0x200, "DSP"); map_regs(0xCC006000, 0x40, "DI", 0xCD006000); map_regs(0xCC006400, 0x100, "SI", 0xCD006400);
    map_regs(0xCC006800, 0x80, "EXI", 0xCD006800); map_regs(0xCC006C00, 0x20, "AI", 0xCD006C00); map_regs(0xCD000000, 0x100, "IPC"); map_regs(0xCD800000, 0x1000, "HW");
    uc::mmio_bus().map(0xCC008000, 0x100, &g_fifo, "GX FIFO");
    uc::mmio_set_gx_fifo(&g_fifo);
}
// The whole guest memory (MEM1, MEM2) at one retrace. Equal lines: the two runs are the same game so far, not only the same picture.
// "live" is both without the unused part of every stack: a translation that keeps other registers in the frames leaves other leftovers there.
std::string memory_line(uc::GuestBase memory, uint64_t retrace, const std::vector<std::pair<uint32_t, uint32_t>>& dead) {
    const auto hash = [&](uint32_t at, uint32_t size) {
        uint64_t h = 0xcbf29ce484222325ull;
        for (uint32_t i = 0; i < size; i += 8) { uint64_t v; std::memcpy(&v, memory + (at + i), 8); h = (h ^ v) * 0x9E3779B97F4A7C15ull; h ^= h >> 32; }
        return h;
    };
    uint64_t live = 0xcbf29ce484222325ull;
    auto ranges = dead;
    std::sort(ranges.begin(), ranges.end());
    const auto add = [&](uint64_t v) { live = (live ^ v) * 0x9E3779B97F4A7C15ull; live ^= live >> 32; };
    const auto add_memory = [&](uint32_t from, uint32_t to) { for (uint32_t i = from; i < to; i += 4) { uint32_t v; std::memcpy(&v, memory + (i & 0x3FFFFFFFu), 4); add(v); } };
    for (const auto& [first, last] : {std::pair{0x80000000u, 0x81800000u}, std::pair{0x90000000u, 0x94000000u}}) {
        uint32_t at = first;
        for (const auto& [low, high] : ranges) if (low >= at && high <= last) { add_memory(at, low & ~3u); add(low); add(high); at = high & ~3u; }
        add_memory(at, last);
    }
    char text[128];
    std::snprintf(text, sizeof text, "memory %llu mem1 %016llx mem2 %016llx live %016llx", (unsigned long long)retrace, (unsigned long long)hash(0, 0x01800000), (unsigned long long)hash(0x10000000, 0x04000000), (unsigned long long)live);
    return text;
}
}

namespace uc {
int replay_run(const ReplayOptions& options, const std::function<void(const ReplayMark&)>& on_mark) {
    intro_init(true);
    const auto pacing = pacing_for_limit(30, 0, false, false);   // the original 30 Hz update
    game_pacing_init(pacing.unlock_60, pacing.game_hz);
    const auto dol_bytes = slurp(options.data / "sys" / "main.dol");
    const auto dol = parse_dol(dol_bytes);
    if (!dol.ok) fatal("main.dol: %s", dol.error.c_str());
    guest_mem_init();
    ppc::Ctx boot{};
    boot.mem = guest_mem_base();
    for (const auto& s : dol.image.sections) std::memcpy(boot.mem + (s.address & 0x3FFFFFFFu), dol_bytes.data() + s.file_offset, s.size);
    uint8_t header[32] = {};
    const auto boot_bin = slurp(options.data / "sys" / "boot.bin");
    std::memcpy(header, boot_bin.data(), std::min<size_t>(32, boot_bin.size()));
    LowMemInfo info;
    info.arena_lo = arena_lo_after_bss(dol.image.bss_address, dol.image.bss_size);
    init_lowmem(boot, header, info);
    map_hardware();
    dispatch_init(uc_functions, uc_function_count, uc_text_begin, uc_text_end);
    DvdFs dvd;
    if (!dvd.open_root(options.data / "files")) fatal("no game files under %s", (options.data / "files").string().c_str());
    game_language_init(GameLanguage{}.guest_index);
    std::fprintf(stderr, "[replay] boot: %u functions\n", unsigned(uc_function_count));

    Sched sched(boot.mem, options.guest_stack);
    set_deterministic_clock(true);
    sched.set_deterministic(true);
    sched.set_deadlock_timeout_ms(options.patience_ms);   // a memory card can take its time
    sched.set_ordered_async(true);   // the same game on a slow console as on a fast computer
    NativeInput input;
    input.demo_play(options.demo);
    SaveFs saves(options.saves);
    save_hle_init(saves);
    DvdSession session(dvd);
    dvd_log(false, true);   // which files the run opens: what has to be on the memory card
    test_state_set_god(true);
    test_state_set_skip_tutorials(true);
    os_hle_init(sched, boot.mem, 0x817F0000);
    sched.irq_ctx().r[1] = 0x817EFF00;

    std::atomic<bool> stop{false}, done{false};
    std::mutex digest_mutex;   // the guest and the sink both write lines
    const auto started = Clock::now();
    auto last = started;
    ReplayMark previous{};
    uint64_t thread_before[32][2] = {}, switches_before = 0;
    vi_hle_init(sched, kViPeriodNtsc, [&] {   // runs on the guest's core, between two guest instructions
        const uint64_t retraces = vi_stats().retraces;
        if (options.on_retrace) options.on_retrace();
        if (retraces % 60 == 0) {
            const auto now = Clock::now();
            const auto pace = game_pacing_stats();
            const auto gx = gx_stats();
            ReplayMark total{retraces, pace.calls, gx.draws, ms(now - started), 0, 0};
            for (int id = 1; id < 32; ++id) { const double run = double(sched.thread_run_ns(id)) / 1e6; total.guest_ms += run; if (id == 1) total.main_ms = run; }
            const ReplayMark step{retraces, total.frames - previous.frames, total.draws - previous.draws, ms(now - last), total.guest_ms - previous.guest_ms, total.main_ms - previous.main_ms};
            on_mark(step);
            {   // which guest thread held the turn, and how much of that it computed: the rest is waiting for the disc, the renderer or another host thread
                std::string line; const double frames = step.frames ? double(step.frames) : 1;
                for (int id = 1; id < 32; ++id) {
                    const double run = double(sched.thread_run_ns(id) - thread_before[id][0]) / 1e6 / frames, cpu = double(sched.thread_cycles_of(id) - thread_before[id][1]) / 1e6 / frames;
                    thread_before[id][0] = sched.thread_run_ns(id); thread_before[id][1] = sched.thread_cycles_of(id);
                    if (run >= 0.05) { char text[64]; std::snprintf(text, sizeof text, "  %d: %.2f cpu %.2f", id, run, cpu); line += text; }
                }
                const uint64_t switches = sched.switch_stats().switches;
                std::fprintf(stderr, "[threads] retrace %llu ms/frame%s  switches/frame %.0f\n", (unsigned long long)retraces, line.c_str(), double(switches - switches_before) / frames); std::fflush(stderr);
                switches_before = switches;
            }
            if (options.digest) {
#if defined(UC_VITA_CODE) && !defined(UC_TRACE_MEM)
                hit_mesh_finish(); views_finish(); physics_finish();
#endif
                ax_join_mixer(sched.irq_ctx());   // a sound frame that is still being mixed belongs to this moment
                const std::string line = memory_line(guest_mem_base(), retraces, [&] { auto dead = sched.dead_stacks(); dead.push_back({kModelScratch, kWorkersEnd});
                    if (std::getenv("UC_MODEL_SPLIT")) for (const auto& range : {std::pair{0x806A5600u, 0x806AB78Cu}, {kModelRotation, kModelRotation + 16}, {0x806C3A90u, 0x806C3A94u}, {0x806C3C68u, 0x806C3C70u}}) dead.push_back(range);   /* scratch of the models: whichever core ran last */ return dead; }());
                if (const char* text = std::getenv("UC_DUMP_MEMORY"); text && std::strtoull(text, nullptr, 10) == retraces) {   // UC_DUMP_MEMORY=<retrace>: both RAM blocks to $UC_DUMP_FILE, to find what two runs differ in
                    const char* path = std::getenv("UC_DUMP_FILE");
                    if (std::FILE* f = std::fopen(path ? path : "memory.bin", "wb")) {
                        const GuestBase memory = guest_mem_base();
                        std::fwrite(memory + 0x80000000u, 1, 0x01800000, f); std::fwrite(memory + 0x90000000u, 1, 0x04000000, f); std::fclose(f);
                    }
                }
                std::lock_guard lock(digest_mutex); std::fprintf(options.digest, "%s\n", line.c_str());
            }
            previous = total; last = now;
        }
        if (options.stop_retrace && retraces >= options.stop_retrace && !stop) { if (options.on_stop) options.on_stop(); stop = true; }
    });
    if (options.on_thread_start) sched.set_start_hook([&options](Thread* t) { options.on_thread_start(t->id); });
    Thread* main_thread = sched.create(0x805F88D8, 16, [entry = dol.image.entry](ppc::Ctx& c) { c.r[1] = 0x817D0000; call_indirect(c, entry); }, &boot);
    input.focus(true);
    input_hle_init(&input, nullptr);
    game_input_init(&input, false, nullptr);
    prompt_hooks_init(default_bindings(), false);
    audio_hle_init(sched, [](std::span<const int16_t>) {}, false);
    gx::Packets packets;
    gx_hle_init(sched, boot.mem, &packets, false);
    gx_set_texture_budget(options.texture_budget);
    sched.set_shutdown_hook([&] { packets.cancel(); });

    gx::PacketRecorder recorder;   // the sink's
    if (options.packets) { std::fwrite(gx::kPacketRecording, 1, sizeof gx::kPacketRecording, options.packets); recorder.record_to(options.packets, options.packets_from, options.packets_to); }
    frame_file::Writer frames; uint64_t frame_number = 0;   // the sink's
    if (options.frames) frames.open(options.frames);
    std::thread sink([&] {   // stands in for the renderer: takes each frame, frees it, reports it finished
        while (!done) {
            if (!packets.wait_ready(std::chrono::milliseconds(20))) continue;
            while (auto packet = packets.try_take()) {
                const uint64_t serial = packet->serial;
                if (options.digest || options.packets) if (const auto frame = recorder.add(*packet); frame && options.digest) {
                    const std::string line = gx::digest_line(*frame);
                    std::lock_guard lock(digest_mutex); std::fprintf(options.digest, "%s\n", line.c_str());
                }
                if (frames) { if (frame_number >= options.frames_from && frame_number < options.frames_to) frames.add(*packet); frame_number += packet->present; }
                if (options.on_packet) options.on_packet(*packet);
                packet.reset();
                packets.complete(serial);
                gx_completed(serial);
            }
        }
    });
    std::atomic<bool> coordinator_done{false};
    std::thread coordinator([&] {
        sched.run(main_thread);
        stop = true;
        coordinator_done.store(true, std::memory_order_release);
    });
    uint64_t seen = 0;
    auto progress = Clock::now();
    int result = 0;
    while (!stop) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        const uint64_t now = vi_stats().retraces;
        if (now != seen) { seen = now; progress = Clock::now(); }
        else if (Clock::now() - progress > std::chrono::seconds(options.stall_seconds)) {
            std::fprintf(stderr, "[replay] no progress for %d s at retrace %llu\n%s\n", options.stall_seconds, (unsigned long long)now, sched.switch_report().c_str());
            result = 4; break;
        }
    }
    const auto step = [&](const char* name) { if (options.on_end_step) options.on_end_step(name); };
    step("scheduler"); sched.shutdown(); packets.cancel();
    step("guest threads");
    // The benchmark stop flag can precede scheduler exit. Retry from outside
    // the coordinator, which can itself be asleep on the completion signal.
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        const auto until = Clock::now() + std::chrono::milliseconds(250u << attempt);
        while (!coordinator_done.load(std::memory_order_acquire) && Clock::now() < until)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (coordinator_done.load(std::memory_order_acquire)) break;
        std::fprintf(stderr, "[end] scheduler wake retry %u\n", attempt+1);
        std::fflush(stderr);
        sched.shutdown();
    }
    if (!coordinator_done.load(std::memory_order_acquire)) {
        std::fprintf(stderr, "[end] coordinator still pending after retries\n");
        std::fflush(stderr);
    }
    coordinator.join();
    step("packet sink"); done = true; sink.join();
    step("graphics"); gx_hle_shutdown();
    step("audio"); audio_hle_shutdown();
    step("input and saves"); game_input_shutdown(); input_hle_init(nullptr); save_hle_shutdown();
    step("scheduler memory");
    return result;
}
}

#ifndef __vita__
int main(int argc, char** argv) {
    if (argc < 4) { std::fprintf(stderr, "usage: uc_replay <data folder> <demo> <save folder, written to> [stop retrace] [--digest <file>] [--packets <file> <first frame> <end frame>] [--frames <file> <first frame> <end frame>] [--stream <file> <first frame> <end frame>]\n"); return 2; }
    uc::install_crash_handlers();
    uc::ReplayOptions options;
    options.data = argv[1]; options.demo = argv[2]; options.saves = argv[3];
    int at = 4;
    if (argc > at && argv[at][0] != '-') options.stop_retrace = std::strtoull(argv[at++], nullptr, 10);
    std::unique_ptr<std::FILE, int (*)(std::FILE*)> digest(nullptr, std::fclose), packets(nullptr, std::fclose), frames(nullptr, std::fclose), stream(nullptr, std::fclose);
    const auto open = [](auto& file, const char* path) { file.reset(std::fopen(path, "wb")); if (!file) { std::fprintf(stderr, "cannot write %s\n", path); std::exit(2); } return file.get(); };
    for (; at < argc; ++at) {
        const std::string option = argv[at];
        if (option == "--digest" && at + 1 < argc) options.digest = open(digest, argv[++at]);
        else if (option == "--packets" && at + 3 < argc) {
            options.packets = open(packets, argv[++at]);
            options.packets_from = std::strtoull(argv[++at], nullptr, 10); options.packets_to = std::strtoull(argv[++at], nullptr, 10);
        } else if (option == "--frames" && at + 3 < argc) {
            options.frames = open(frames, argv[++at]);
            options.frames_from = std::strtoull(argv[++at], nullptr, 10); options.frames_to = std::strtoull(argv[++at], nullptr, 10);
#ifdef UC_GX_TAP
        } else if (option == "--stream" && at + 3 < argc) {
            std::FILE* const to = open(stream, argv[++at]); const uint64_t from = std::strtoull(argv[++at], nullptr, 10); static std::unique_ptr<stream_file::Writer> writer;
            writer = std::make_unique<stream_file::Writer>(to, from, std::strtoull(argv[++at], nullptr, 10)); gx::stream_tap = writer.get();
#endif
        } else { std::fprintf(stderr, "unknown or incomplete option %s\n", option.c_str()); return 2; }
    }
    return uc::replay_run(options, [](const uc::ReplayMark& m) { std::printf("%s\n", uc::replay_line(m).c_str()); std::fflush(stdout); });
}
#endif
