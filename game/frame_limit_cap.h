#pragma once
#include <cstdint>
#include <optional>
#include "device_policy.h"

namespace uc {
// The highest frame rate limit ordinary launches offer. The Steam Deck (OLED: a 90 Hz display) stops at 90, and "unlimited" there means 90; a desktop has no
// cap (0), so every limit and "unlimited" stay as they were.
inline constexpr uint32_t kMaxFrameLimit = kDevicePolicy.max_frame_limit;
// Test-server CLI runs may explicitly request unlimited; config and ordinary launches keep the platform cap.
inline std::optional<uint32_t> clamp_frame_limit(std::optional<uint32_t> limit,bool test_unlimited=false,const DevicePolicy& policy=kDevicePolicy) {
    const uint32_t cap=policy.max_frame_limit;
    if (!cap || !limit || (test_unlimited && *limit==0)) return limit;
    return (*limit == 0 || *limit > cap) ? cap : *limit;
}
}  // namespace uc
