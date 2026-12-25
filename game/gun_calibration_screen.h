#pragma once
#include "light_gun_input.h"
#include <mutex>
#include <string>
namespace uc {
// What the player sees of the light guns' calibration: the offer in the title screen's lower right corner, then the targets, whose turn it is and how it went.
class GunCalibrationScreen {
public:
    explicit GunCalibrationScreen(std::string language) : language_(std::move(language)) {}
    struct State { LightGunInput::Calibration calibration; GunScreen screen; };
    void show(const State& state) { std::lock_guard lock(mutex_); state_=state; }   // main loop
    void build();   // the renderer's thread, inside an ImGui frame with the menu's fonts
    // The targets sit at fixed places of the monitor: can the game's window show all of them?
    static bool has_room(const GunScreen&);
private:
    const char* tr(std::string_view key) const;
    std::string language_;
    std::mutex mutex_;
    State state_;
};
}
