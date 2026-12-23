#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
// The graphics command stream (UC_GX_STREAM, project/gx-stream.cfg): what the game's graphics library writes to 0xCC008000, kept as the console's bytes.
namespace uc {
struct GxStreamList;   // the display list being recorded, and where the bytes went before it
struct GxStreamOut { uint8_t *at = nullptr, *end = nullptr; GxStreamList* list = nullptr; };   // where the next byte goes: the command buffer, or guest memory while a display list is recorded
inline GxStreamOut gx_stream_out;   // the command buffer's; guest baton only. A context writes to its own `gx` (runtime/ppc_rt.h), which is this one unless somebody changed it.
void gx_stream_full(GxStreamOut& out, int size, uint32_t value);
inline void gx_stream_write(GxStreamOut& out, int size, uint32_t value) {
    if (out.end - out.at < 4) { gx_stream_full(out, size, value); return; }
    value = __builtin_bswap32(value << (32 - size * 8));
    std::memcpy(out.at, &value, 4);
    out.at += size;
}
inline void gx_stream_write(int size, uint32_t value) { gx_stream_write(gx_stream_out, size, value); }
// Lends the command buffer to `out`, for another thread than the game's; what the game's thread writes meanwhile goes to `side`. The other thread publishes full pieces as usual and
// the rest with gx_stream_publish(). _return() takes the buffer back, when that thread has stopped, and says where `side` ends.
void gx_stream_lend(GxStreamOut& out, uint8_t* side, size_t size);
void gx_stream_publish();
uint8_t* gx_stream_return();
// The movie player reuses its picture buffers without waiting for draw-done. For the next frames the guest waits at the end of each batch until it has been read.
#ifdef UC_GX_STREAM
void gx_stream_careful();
#else
inline void gx_stream_careful() {}
#endif
// The buffer has two halves. Bytes stay where they are written, one after the other, until gx_stream_switch() goes on in the other half.
void gx_stream_reset(void (*publish)());   // `publish` runs each time another piece (16 KB) is there
std::span<const std::byte> gx_stream_take();   // the bytes since the last call; they follow on the ones before and can end inside a command
bool gx_stream_wants_switch();   // more than half of this half is used
void gx_stream_switch();         // only between commands, with everything taken and nobody reading the other half any more
}
