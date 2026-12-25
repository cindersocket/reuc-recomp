#pragma once
#include "input_bindings.h"
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>
namespace uc {
// The game's texts that name the original console and its controllers, in the words of this port. Every one of them has a line that fits any controller; that one replaces the
// original in the message file. A device with words of its own has a second record, under the id plus the kind in the top byte (the game's own ids stay far below that).
enum class DeviceText:uint8_t {any,mouse,gun,gun_slap,gun_shoot_off,gun_aim_off,gun_moved};   // gun: also the reload by magazine release and palm strike; the others differ from it in how the gun reloads. gun_moved: names no button, for a gun whose buttons do something else than usual
// The message file with the port's texts; the original bytes when it is not a message file this port knows. language: the file's code (mes_<language>.txtres); unknown ones get English.
std::vector<uint8_t> with_device_texts(std::span<const uint8_t> file,std::string_view language);
// The record to show instead of `id`: the device's own, the gun's for a gun without one, else `id`.
uint32_t device_text_id(uint32_t id,DeviceText);
bool gun_text_fits(uint32_t id,const Bindings&);   // false: the gun's text names a button that this table uses for something else
// Codes in the texts that the prompt hook draws as the player's own control (prompt_bridge.cpp, glyph_actions). The game's font has pictures of the original buttons under
// U+0391..U+03A9; these use the ones the port never needs otherwise.
struct DeviceTextRow {uint32_t id;DeviceText kind;const char* lines[6];};   // us, jp, fr, ge, it, sp; lines end with \n
std::span<const DeviceTextRow> device_text_rows();
}
