#pragma once
#include "input_bindings.h"
#include "input_prompts.h"
#include <array>
#include <mutex>
#include <string>
namespace uc {
// The offer to skip all tutorials, in the lower right corner of a tutorial page (game/tutorial_skip.h decides). It is also the target to click or to shoot at.
class TutorialSkipScreen {
public:
    static constexpr uint16_t kKey=23;                                              // T
    static constexpr PhysicalInput kGunHold{PhysicalKind::gun_button,2},kPadHold{PhysicalKind::pad_button,6};   // the front button; Start
    explicit TutorialSkipScreen(std::string language) : language_(std::move(language)) {}
    struct State { PromptDevice device; float progress=0; bool over=false; };
    void show(const State& state) { std::lock_guard lock(mutex_); state_=state; }   // main loop
    bool hit(float x,float y);   // 0..1 of the window: on the offer as it was drawn last
    void build();                // the renderer's thread, inside an ImGui frame with the menu's fonts
private:
    std::string language_;
    std::mutex mutex_;
    State state_;
    std::array<float,4> box_{};
};
}
