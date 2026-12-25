#pragma once
#include <cstddef>
#include <cstdint>

namespace uc {
// The signs in the game's text fonts that are no letters: buttons, the stick, infinity, an arrow, a star. These are the port's own drawings, made
// from lines and arcs, so they are sharp at any size and nothing of the game's art is in them.
bool has_font_sign(uint32_t code);   // code: the character the game's fonts use for the sign
// Draws the sign into a cell of width x height pixels of RGBA8 (white, with a black border as the letters have); `stride` is a row's length in pixels.
void draw_font_sign(uint32_t code, uint8_t* rgba, int width, int height, size_t stride);
} // namespace uc
