#include "clock.h"
#include "fatal.h"
#include "mmio.h"
#include "hle/os.h"
#include "ppc_rt.h"
#ifdef UC_GX_STREAM
#include "gx_stream.h"
#endif

namespace {
uc::MmioDevice* gx_fifo_device;
}
namespace uc { void mmio_set_gx_fifo(MmioDevice* device) { gx_fifo_device = device; } }
namespace ppc {
uint32_t mmio_read(uint32_t ea, int size) { return uc::mmio_bus().read(ea, size); }
#ifdef UC_GX_STREAM
void mmio_write(Ctx& c, uint32_t ea, int size, uint32_t v) {
    if (ea - 0xCC008000u < 8) [[likely]] uc::gx_stream_write(*c.gx, size, v); else mmio_write(ea, size, v);
}
#endif
void mmio_write(uint32_t ea, int size, uint32_t v) {
#ifdef UC_GX_STREAM
    if (ea - 0xCC008000u < 8) [[likely]] { uc::gx_stream_write(size, v); return; }
#endif
    if (ea == 0xCC008000u && gx_fifo_device) [[likely]] { gx_fifo_device->write(0, size, v); return; }
    uc::mmio_bus().write(ea, size, v);
}
[[noreturn]] void trap(uint32_t addr, const char* what) { uc::fatal_guest(addr, what); }
uint64_t timebase() { return uc::now_ticks(); }
#if defined(UC_VITA_CODE) && !defined(UC_TRACE_MEM)
}
bool model_poll_held(ppc::Ctx&);   // runtime/hle/model_split.h: two cores run guest code, no safe point now
namespace ppc {
void poll_slow(Ctx& c) { if (!model_poll_held(c)) uc::os_sched().safe_point(); }
#else
void poll_slow(Ctx&) { uc::os_sched().safe_point(); }
#endif
}  // namespace ppc
