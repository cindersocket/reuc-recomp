// The PS Vita's first program: replays a recorded run of the game without graphics or sound and reports how long a game frame takes (game/replay_main.cpp).
// Results: on the screen and in ux0:data/umbrella/bench.log. The options are lines of ux0:data/umbrella/bench.txt, all optional:
//   stop 12000    the retrace to stop at (60 per game second)
#ifdef UC_VITA_DRAW
#include "draw.h"
#endif
#include "font5x7.h"
#include "platform_vita.h"
#include "profile.h"
#include "gx_direct.h"
#include "fatal.h"
#include "replay.h"
#include "vita_cores.h"
#include <span>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <malloc.h>
#include <mutex>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <sstream>
#include <vector>

// Main memory: 88 MB of guest RAM, the thread stacks' bookkeeping, meshes, textures and the disc's file table. The program's own code (about 40 MB) and the threads'
// stacks come out of the rest of the app's budget.
#ifdef UC_VITA_MEMORY
int _newlib_heap_size_user = 144 * 1024 * 1024;   // guest RAM is part of the program (runtime/guest_mem_compact.cpp)
#else
int _newlib_heap_size_user = 232 * 1024 * 1024;
#endif
unsigned int sceUserMainThreadStackSize = 1024 * 1024;

namespace {
constexpr int kWidth = 960, kHeight = 544, kScale = 2;
uint32_t* g_pixels;
std::mutex g_screen;

void open_screen() {
    const SceUID block = sceKernelAllocMemBlock("screen", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 2 * 1024 * 1024, nullptr);
    void* base = nullptr;
    if (block < 0 || sceKernelGetMemBlockBase(block, &base) < 0) return;
    g_pixels = static_cast<uint32_t*>(base);
    std::memset(g_pixels, 0, kWidth * kHeight * 4);
    SceDisplayFrameBuf frame{};
    frame.size = sizeof frame; frame.base = base; frame.pitch = kWidth; frame.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8; frame.width = kWidth; frame.height = kHeight;
    sceDisplaySetFrameBuf(&frame, SCE_DISPLAY_SETBUF_NEXTFRAME);
}
void print_at(int row, const std::string& text, uint32_t color = 0xFFFFFFFF) {   // clears the rest of the row
    std::lock_guard lock(g_screen);
    if (!g_pixels) return;
    const int top = 24 + row * 9 * kScale;
    if (top + 8 * kScale > kHeight) return;
    for (int y = 0; y < 8 * kScale; ++y) std::fill_n(g_pixels + (top + y) * kWidth, kWidth, 0xFF000000u);
    int x = 24;
    for (char ch : text) {
        if (ch >= 'a' && ch <= 'z') ch = char(ch - 32);
        if (x + 6 * kScale > kWidth) break;
        if (ch >= 32 && ch < 96)
            for (int y = 0; y < 7 * kScale; ++y) for (int i = 0; i < 5 * kScale; ++i)
                if (kFont5x7[ch - 32][y / kScale] >> (4 - i / kScale) & 1) g_pixels[(top + y) * kWidth + x + i] = color;
        x += 6 * kScale;
    }
}
void wait_for_exit() {
    SceCtrlData pad{};
    do { sceKernelDelayThread(50000); sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT); sceCtrlPeekBufferPositive(0, &pad, 1); } while (!(pad.buttons & SCE_CTRL_START));
    sceKernelExitProcess(0);
}
void show_error(const std::string& message) {
    for (size_t at = 0, row = 20; at < message.size() && row < 25; at += 74, ++row) print_at(int(row), message.substr(at, 74), 0xFF6060FF);
    print_at(26, "details: ux0:data/umbrella/bench.log   start: exit");
    wait_for_exit();
}
// `cores` in bench.txt: the same work on each core, before the replay starts. A core that needs longer runs something else as well; "ran" is the kernel's own count.
struct CoreTest { int core; double wall_ms = 0, ran_ms = 0; };
int core_test(SceSize, void* argument) {
    auto& test = **static_cast<CoreTest**>(argument);
    const auto ran = [] { SceKernelThreadInfo info{}; info.size = sizeof info; sceKernelGetThreadInfo(sceKernelGetThreadId(), &info); return uint64_t(info.runClocks); };
    const uint64_t wall = sceKernelGetProcessTimeWide(), before = ran();
    uint32_t left = 40000000;
    asm volatile("1: subs %0, %0, #1\n bne 1b" : "+r"(left) : : "cc");
    test.ran_ms = double(ran() - before) / 1000; test.wall_ms = double(sceKernelGetProcessTimeWide() - wall) / 1000;
    return 0;
}
void test_cores() {
    SceKernelThreadInfo self{}; self.size = sizeof self; sceKernelGetThreadInfo(sceKernelGetThreadId(), &self);
    for (int round = 0; round < 6; ++round) {
        const bool together = round >= 3;
        CoreTest tests[4] = {{0}, {1}, {2}, {3}}; SceUID ids[4]; const int count = uc::vita_fourth_core() ? 4 : 3;
        for (int i = 0; i < count; ++i) {
            CoreTest* argument = &tests[i];
            ids[i] = sceKernelCreateThread("core test", core_test, self.currentPriority, 0x2000, 0, SCE_KERNEL_CPU_MASK_USER_0 << i, nullptr);
            sceKernelStartThread(ids[i], sizeof argument, &argument);
            if (!together) sceKernelWaitThreadEnd(ids[i], nullptr, nullptr);
        }
        for (int i = 0; i < count; ++i) { if (together) sceKernelWaitThreadEnd(ids[i], nullptr, nullptr); sceKernelDeleteThread(ids[i]); }
        std::fprintf(stderr, "[cores] %s:", together ? "together" : "one by one");
        for (const auto& t : std::span(tests, count)) std::fprintf(stderr, "  core %d wall %.1f ran %.1f ms", t.core, t.wall_ms, t.ran_ms);
        std::fprintf(stderr, "  priority %d\n", self.currentPriority); std::fflush(stderr);
    }
}
double median(std::vector<double> values) {
    if (values.empty()) return 0;
    std::nth_element(values.begin(), values.begin() + values.size() / 2, values.end());
    return values[values.size() / 2];
}
}

int main() {
    const std::filesystem::path root = uc::kVitaData;
    sceIoMkdir("ux0:data", 0777); sceIoMkdir(root.c_str(), 0777); sceIoMkdir((root / "saves").c_str(), 0777);
    uc::vita_log_open((root / "bench.log").c_str());
#ifndef UC_VITA_DRAW   // there the display is the renderer's, and the text goes to the log only
    open_screen();
#endif
    uc::vita_set_error_screen(show_error);
    uc::install_crash_handlers();
    scePowerSetArmClockFrequency(444); scePowerSetBusClockFrequency(222); scePowerSetGpuClockFrequency(222); scePowerSetGpuXbarClockFrequency(166);

    uc::ReplayOptions options;
    options.data = root / "DATA"; options.demo = root / "bench.demo"; options.saves = root / "saves";
    bool separate = false;
    bool profile = false, cores = false; int profiled = 1;
    uint64_t expect_retrace = 0; double expect_draws = 0;
    setenv("UC_SAVE_TRACE", "1", 1);   // the reason behind every save error goes to the log
    setenv("UC_AX_DEFER", "1", 1);   // sound is mixed on another core, as in a live game (runtime/ax_audio.cpp); `env UC_AX_DEFER 0` mixes it inline
    std::ifstream config(root / "bench.txt");
    for (std::string line; std::getline(config, line);) {
        std::istringstream words(line); std::string name; words >> name;
        if (name == "stop") words >> options.stop_retrace;
        if (name == "env") { std::string key, value; words >> key >> value; setenv(key.c_str(), value.c_str(), 1); }   // env <NAME> <value>: the switches the other ports take from the environment
        else if (name == "profile") { profile = true; if (int id; words >> id) profiled = id; }   // profile [guest thread]: 1 is the main thread, 4 the sound's, 0 the one that reads the graphics commands
        else if (name == "cores") cores = true;
        else if (name == "separate") separate = true;   // with UC_VITA_DRAW: a scene for every draw (renderer/vita_gl.h)
        else if (name == "expect") words >> expect_retrace >> expect_draws;
    }
    char text[160];
    if (profile) { uc::vita_profile_start((root / "samples.bin").c_str()); options.on_retrace = uc::vita_profile_retrace; options.on_thread_start = [profiled](int id) { if (id == profiled) uc::vita_profile_this_thread(); }; options.on_stop = uc::vita_profile_leave; if (!profiled) uc::gx_reader_began = uc::vita_profile_this_thread; }
    options.on_end_step = [](const char* name) { std::fprintf(stderr, "[end] %s\n", name); std::fflush(stderr); print_at(11, (std::string("ending: ") + name + "                    ").c_str()); };
    const char* model = sceKernelGetModel() == SCE_KERNEL_MODEL_VITATV ? "Vita TV" : "Vita";
    std::snprintf(text, sizeof text, "Umbrella Chronicles speed test   %s   CPU %d MHz", model, scePowerGetArmClockFrequency());
    print_at(0, text); std::fprintf(stderr, "%s\n", text);
    print_at(1, "No picture or sound: it replays a recorded game and times it.");
    print_at(3, "starting...");
    if (cores) test_cores();
    for (const char* file : {"DATA/sys/main.dol", "DATA/sys/boot.bin", "DATA/files/opening.bnr", "bench.demo"}) {
        SceIoStat stat;
        if (sceIoGetstat((root / file).c_str(), &stat) < 0) uc::fatal("missing file: ux0:data/umbrella/%s", file);
    }
#ifdef UC_VITA_DRAW
    uc::vita_draw(separate); options.patience_ms = 300000; options.stall_seconds = 240;
#endif
    std::vector<double> wall, guest, game;
    const int result = uc::replay_run(options, [&](const uc::ReplayMark& m) {
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
        const std::string line = uc::replay_line(m);
        const auto heap = mallinfo();
        std::fprintf(stderr, "%s heap_mb %.1f\n", line.c_str(), heap.uordblks / 1048576.0);
        if (profile) std::fprintf(stderr, "%s\n", uc::vita_profile_line().c_str());
        if (expect_retrace && m.retrace == expect_retrace) {
            const double draws = m.frames ? double(m.draws) / m.frames : 0;
            if (draws < expect_draws * 0.95 || draws > expect_draws * 1.05)
                uc::fatal("not the recorded game: %.0f draws a frame at retrace %llu, expected %.0f. The times mean nothing.", draws, (unsigned long long)m.retrace, expect_draws);
        }
        if (m.frames < 5) return;   // loading
        wall.push_back(m.wall_ms / m.frames); guest.push_back(m.guest_ms / m.frames); game.push_back(m.main_ms / m.frames);
        std::snprintf(text, sizeof text, "game second %llu   %.0f draws a frame   heap %.0f MB", (unsigned long long)(m.retrace / 60), double(m.draws) / m.frames, heap.uordblks / 1048576.0);
        print_at(3, text);
        std::snprintf(text, sizeof text, "now:     %7.1f ms a frame   (game thread %.1f)   = %.1f fps", wall.back(), game.back(), 1000 / wall.back());
        print_at(5, text, 0xFF60FFFF);
        const size_t last = std::min<size_t>(wall.size(), 30);
        std::snprintf(text, sizeof text, "last 30: %7.1f ms a frame   needed for 30 fps: 33.3", median({wall.end() - last, wall.end()}));
        print_at(6, text);
    });
    uc::vita_profile_stop();
    uc::vita_pgo_write("ux0:data/umbrella/pgo.stream");
    const size_t last = std::min<size_t>(wall.size(), 30);
    std::snprintf(text, sizeof text, "RESULT %d: median of the last %u game seconds: wall %.2f ms a frame, all guest threads %.2f, main thread %.2f", result, unsigned(last),
                  median({wall.end() - last, wall.end()}), median({guest.end() - last, guest.end()}), median({game.end() - last, game.end()}));
    std::fprintf(stderr, "%s\n", text);
    print_at(9, std::string(text).substr(0, 74), 0xFF60FF60); if (std::strlen(text) > 74) print_at(10, text + 74, 0xFF60FF60);
    print_at(12, "finished. log: ux0:data/umbrella/bench.log   start: exit");
    std::fflush(stderr);
    wait_for_exit();
}
