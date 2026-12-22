#pragma once
#include <cstdint>

namespace uc {
// What a device wants by default, apart from what its operating system can do (that is the *_win / *_posix files). Plain values: code that depends on one takes the
// policy as a parameter, so a test checks every device in one build and a platform with several devices can choose at start.
struct DevicePolicy {
    bool gyro_aims;              // the gamepad's gyro aims from the first start
    uint32_t max_frame_limit;    // the highest frame rate limit offered, "unlimited" included; 0 = no cap
    bool ambient_occlusion;      // false: GTAO stays off whatever the config or the command line says
    bool hdr;                    // HDR output is on by default; the renderer falls back to SDR when the display offers none
    bool hdr_format_is_enough;   // a surface that lists HDR10 has HDR on; false: ask SDL whether the window's display has it on
    bool touch_pointer;          // the pointer is a touchscreen: its position is the aim
    bool trackpad_bindings;      // the default gamepad table of a pad with trackpads and back paddles
    bool pad_prompts_only;       // button prompts are always the gamepad's
    bool pin_guest_threads;      // keep the guest threads on one physical core with its SMT sibling free
};
inline constexpr DevicePolicy kDesktopPolicy{
    .gyro_aims=false, .max_frame_limit=0, .ambient_occlusion=true, .hdr=false, .hdr_format_is_enough=false,
    .touch_pointer=false, .trackpad_bindings=false, .pad_prompts_only=false, .pin_guest_threads=false};
inline constexpr DevicePolicy kSteamDeckPolicy{   // the OLED model: a 90 Hz HDR display
    .gyro_aims=true, .max_frame_limit=90, .ambient_occlusion=false, .hdr=true, .hdr_format_is_enough=true,
    .touch_pointer=true, .trackpad_bindings=true, .pad_prompts_only=true, .pin_guest_threads=true};
#ifdef __linux__
inline constexpr const DevicePolicy& kDevicePolicy=kSteamDeckPolicy;   // the Linux build is the Steam Deck's
#else
inline constexpr const DevicePolicy& kDevicePolicy=kDesktopPolicy;
#endif
}
