#pragma once
namespace uc {
// What a build can do at all, decided when it is compiled: the menus and the launchers list nothing else. What a graphics API lacks is in backend_ui.h, what the GPU at hand lacks in the
// feature report (greyed out, with the reason). Plain values, so a test checks every system in one build.
struct PlatformUi {
    bool vendor_upscalers;       // DLSS, FSR, their frame generation and DLSS 5: Windows runtimes (elsewhere upscalers_unavailable.cpp)
    bool directx;                // DirectX 11 and 12 beside Vulkan
    bool ray_tracing;            // a driver may offer ray queries
    bool hdr;                    // HDR output has been seen to work
    bool exclusive_fullscreen;   // a full screen mode that differs from the borderless one
    bool shows_every_frame;      // more pictures than the display's refresh rate can reach the screen; false: limits above it are not offered
};
inline constexpr PlatformUi kWindowsUi{.vendor_upscalers=true,.directx=true,.ray_tracing=true,.hdr=true,.exclusive_fullscreen=true,.shows_every_frame=true};
inline constexpr PlatformUi kLinuxUi{.vendor_upscalers=false,.directx=false,.ray_tracing=true,.hdr=true,.exclusive_fullscreen=true,.shows_every_frame=true};   // the Steam Deck, Linux desktops and Android
inline constexpr PlatformUi kMacUi{.vendor_upscalers=false,.directx=false,.ray_tracing=false,.hdr=false,.exclusive_fullscreen=false,.shows_every_frame=false};   // MoltenVK has no ray queries; HDR falls back to SDR
#if defined(_WIN32)
inline constexpr const PlatformUi& kPlatformUi=kWindowsUi;
#elif defined(__APPLE__)
inline constexpr const PlatformUi& kPlatformUi=kMacUi;
#else
inline constexpr const PlatformUi& kPlatformUi=kLinuxUi;
#endif
}
