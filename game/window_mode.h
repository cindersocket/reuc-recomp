#pragma once
#include "options.h"
#ifdef _WIN32
#ifdef _WIN32
#include <intrin.h> // Load Clang intrinsic guards before SDL3.2 compatibility definitions.
#endif
#endif
#include <SDL3/SDL_keycode.h>
struct SDL_Window;
namespace uc {
void configure_window_mode(SDL_Window* window,WindowMode mode,int width,int height);
// The same while the game runs, on the monitor `display` (0: where the window is). A window that fills another monitor first becomes a window there: a full-screen window cannot be moved
// on every system. Windowed: `width` x `height` in the middle of that monitor.
void change_window_mode(SDL_Window* window,WindowMode mode,uint32_t display,int width,int height);
bool cursor_release_key(WindowMode mode,SDL_Keycode key);
}
