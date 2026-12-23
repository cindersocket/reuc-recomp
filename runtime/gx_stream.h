#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
// The graphics command stream (UC_GX_STREAM, project/gx-stream.cfg): what the game's graphics library writes to 0xCC008000, kept as the console's bytes.
namespace uc {
struct GxStreamOut { uint8_t *at = nullptr, *end = nullptr; };   // where the next byte goes: the command buffer, or guest memory while a display list is recorded
inline GxStreamOut gx_stream_out;   // guest baton only
void gx_stream_full(int size, uint32_t value);
inline void gx_stream_write(int size, uint32_t value) {
    auto& out = gx_stream_out;
    if (out.end - out.at < 4) { gx_stream_full(size, value); return; }
    value = __builtin_bswap32(value << (32 - size * 8));
    std::memcpy(out.at, &value, 4);
    out.at += size;
}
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
