#pragma once
#include "gx_command.h"
#include "gx_packets.h"

namespace uc {
// A renderer that draws while the command stream is being read (UC_GX_STREAM), on the reader's thread: it gets the reader's state at each draw, then the batch, whose
// packet carries no draws. The packet still goes through the queue afterwards, for the pace of the game. Set it before the game starts and leave it.
struct GxDirect {
    virtual ~GxDirect() = default;
    virtual void draw(const gx::CurrentDraw&) = 0;
    virtual void sealed(const gx::FramePacket&) = 0;   // a picture copy, the end of a batch or of a frame
};
inline GxDirect* gx_direct = nullptr;
inline void (*gx_reader_began)() = nullptr;   // called on the reader's thread when it starts, for a profiler
}
