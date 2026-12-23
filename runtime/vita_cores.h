#pragma once
// PS Vita: which core runs what. The guest runs one thread at a time, so all of its threads share one core; the graphics reader has a second one, and the port's other
// threads use every core but the game's.
#include <cstdlib>
#include <psp2/kernel/threadmgr.h>
namespace uc {
// UC_GAME_CORE=<0..2>: the game's core, for timing
inline int vita_game_core() { static const int core = [] { const char* text = std::getenv("UC_GAME_CORE"); return text && text[0] >= '0' && text[0] <= '2' ? text[0] - '0' : 0; }(); return core; }
inline int vita_core_mask(int core) { return SCE_KERNEL_CPU_MASK_USER_0 << core; }
inline int vita_game_mask() { return vita_core_mask(vita_game_core()); }
inline int vita_reader_mask() { return vita_core_mask(vita_game_core() == 1 ? 0 : 1); }
// Threads of one priority on one core do not take turns: a long job holds up a short one that the game waits for. The thread of the short one calls this; it has to
// sleep while it has nothing to do. UC_SHORT_JOBS_FIRST=0: off, for timing.
inline void vita_short_jobs_first() {
    if (const char* text = std::getenv("UC_SHORT_JOBS_FIRST"); text && text[0] == '0') return;
    SceKernelThreadInfo self{}; self.size = sizeof self;
    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &self) >= 0) sceKernelChangeThreadPriority(sceKernelGetThreadId(), self.currentPriority - 8);
}
inline int vita_other_mask() { return SCE_KERNEL_CPU_MASK_USER_ALL & ~vita_game_mask(); }
}
