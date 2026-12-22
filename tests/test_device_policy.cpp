// What each device gets by default (common/device_policy.h): every policy is checked in every build, then the one this build selects.
#include "check.h"
#include "device_policy.h"
#include "options.h"
using namespace uc;

#ifdef __linux__
static_assert(&kDevicePolicy==&kSteamDeckPolicy);
#else
static_assert(&kDevicePolicy==&kDesktopPolicy);
#endif

namespace {
using Codes=std::vector<uint16_t>;
Codes codes(const Bindings& table,Action action) {
    Codes result;
    for(const auto& binding:table[size_t(action)]) result.push_back(binding.input.code);
    return result;
}
}

int main() {
    const auto desktop=default_pad_bindings(kDesktopPolicy),deck=default_pad_bindings(kSteamDeckPolicy);
    const uint16_t press=kPadTrackpadPress+1;
    CHECK((codes(desktop,Action::interact)==Codes{0}) && (codes(deck,Action::interact)==Codes{0,press}));
    CHECK((codes(desktop,Action::confirm)==Codes{0}) && (codes(deck,Action::confirm)==Codes{0,press}));
    CHECK((codes(desktop,Action::screenshot)==Codes{4}) && codes(deck,Action::screenshot).empty());
    CHECK((codes(desktop,Action::recenter)==Codes{7}) && (codes(deck,Action::recenter)==Codes{17}));
    CHECK(!validate_pad_bindings(desktop) && !validate_pad_bindings(deck));

    CHECK(platform_ambient_occlusion(EffectLevel::high,kDesktopPolicy)==EffectLevel::high);
    CHECK(platform_ambient_occlusion(EffectLevel::high,kSteamDeckPolicy)==EffectLevel::off);

    // The options of a first start follow the selected policy. The values are spelled out per system, so a wrong policy value fails here too.
#ifdef __linux__
    constexpr bool is_deck=true;
#else
    constexpr bool is_deck=false;
#endif
    const Options options;
    CHECK(options.gamepad.gyro.mode==(is_deck ? GyroMode::always : GyroMode::off));
    CHECK(options.gamepad.bindings==(is_deck ? deck : desktop));
    CHECK(options.pointer==(is_deck ? PointerMode::absolute : PointerMode::relative));
    CHECK(options.hdr.enabled==is_deck);
    CHECK(options.fps_limit==(is_deck ? std::optional<uint32_t>(90) : std::nullopt));
    CHECK(kDevicePolicy.hdr_format_is_enough==is_deck && kDevicePolicy.pad_prompts_only==is_deck && kDevicePolicy.pin_guest_threads==is_deck);
    return 0;
}
