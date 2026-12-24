#pragma once
namespace uc {
// The speed test's picture (UC_VITA_DRAW): VitaGl draws what the command reader reads, on the reader's thread (runtime/gx_direct.h). `separate`: see vita_gl.h. Compiles the
// programs with the user's own libshacccg.suprx (ur0:data, or next to the program).
void vita_draw(bool separate);   // before the game starts
}
