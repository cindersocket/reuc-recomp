#pragma once
#include "gx_packets.h"

namespace uc {
// The speed test's picture (UC_VITA_DRAW): draws each packet of the replay with VitaGl, on the thread that takes the frames. `separate`: see vita_gl.h. Compiles the
// programs with the user's own libshacccg.suprx (ur0:data, or next to the program).
void vita_draw(const gx::FramePacket& packet,bool separate);
}
