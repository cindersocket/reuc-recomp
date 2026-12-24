#pragma once
#include "ppc_rt.h"
namespace uc {
constexpr uint32_t kModelRotation = 0x80538508;
constexpr uint32_t kModelScratch = 0x93ED0000, kModelStackTop = 0x93EF0000;   // the second core's scratch memory and guest stack (runtime/hle/model_split.h)
constexpr uint32_t kViewsStackTop = 0x93F00000;   // the guest stack of the views on a second core (runtime/hle/views_split.h), 64 KB
constexpr uint32_t kViewsScratch = kViewsStackTop, kModelScratch2 = 0x93F10000, kModelStackTop2 = 0x93F30000, kWorkersEnd = 0x93F80000;   // the same thread's scratch memory; those of the models' second worker; end of what the workers use
constexpr uint32_t kPhysicsStackTop = kWorkersEnd;   // the guest stack of the rigid bodies' step on a second core (runtime/hle/physics_split.h), 256 KB: its solver keeps its matrices there
struct LowMemInfo {
    uint32_t mem1_size = 0x01800000, mem2_size = 0x04000000;
    uint32_t arena_lo = 0, arena_hi = 0x81700000;
    uint32_t mem2_arena_lo = 0x90000800, mem2_arena_hi = 0x933E0000;   // usable MEM2 (the top is left to IOS on a console)
    // 0x93400000 to 0x94000000 is not given to the game: kModelScratch above
    uint32_t ipc_buf_lo = 0x933E0000, ipc_buf_hi = 0x93400000;           // request buffers for the IOS call interface, just above the MEM2 arena
    uint32_t tv_format = 0;   // 0 NTSC, 1 PAL
};
uint32_t arena_lo_after_bss(uint32_t bss_addr, uint32_t bss_size);   // end of BSS rounded up to 32 bytes
void init_lowmem(ppc::Ctx& c, const uint8_t* disc_header32, const LowMemInfo& info);
}
