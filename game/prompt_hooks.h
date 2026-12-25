#pragma once
#include "ppc_rt.h"
#include "input_prompts.h"
#include "device_texts.h"
#include <array>
#include <utility>
#include "hle/gx.h"
namespace uc {
void prompt_hooks_init(const Bindings&,bool trace=false);
void prompt_hooks_set_bindings(const Bindings&);   // any thread (in-game menu); prompts built from the next hook on use them
// Any thread: the table of the gamepad (or, for a PromptDevice with wiimote set, of the Wii Remote) and which device the prompts show (keyboard and mouse until this is called);
// effective from the next hook on.
void prompt_hooks_set_gamepad(const Bindings& pad,const PromptDevice&);
void prompt_hooks_set_gun_hint(unsigned player,std::optional<uint8_t> hint);   // any thread: the GunReloadHint below the game's "reload" for a player with a light gun
void prompt_hooks_set_texts(std::optional<DeviceText> gun);   // any thread: the game's texts have the words of the device the prompts show; gun: which words of a light gun. nullopt: only the words for any controller (a network game shares its memory, texts included)
// The game's own Key Configuration page. It shows what each player has in hand and offers three choices, which are settings of the port: the guest itself always plays with its
// first control type, the only one whose buttons the port presses.
struct ControlPage {
    PromptDevice device; Bindings table;          // the player's controls as they are bound now
    std::optional<uint16_t> gun_reload;           // the gun's reload picture (a code of gun_glyphs.h)
    bool left_stick_looks=false;                  // a gamepad's camera stick
    uint8_t choice=0;                             // 0, 1 or 2: the button that is lit
    std::array<bool,3> offered{true,true,true};   // a choice that is not offered stays where it was
};
void prompt_hooks_set_control_page(unsigned player,const ControlPage&);                 // any thread
void prompt_hooks_set_labels(std::array<std::string,size_t(Action::count)>,std::string look);   // the actions' names in the player's language
std::optional<std::pair<unsigned,uint8_t>> prompt_hooks_take_choice();                  // any thread: a button pressed on that page since the last call: player and choice
struct PromptSnapshot;
std::shared_ptr<const PromptSnapshot> prompt_checkpoint();
void prompt_restore(const PromptSnapshot&);
class PromptScope {
public:
    PromptScope(ppc::Ctx&,uint32_t entry);
    ~PromptScope() noexcept(false);
    PromptScope(const PromptScope&)=delete;
    PromptScope& operator=(const PromptScope&)=delete;
private:
    ppc::Ctx& c_;
    uint32_t entry_,object_=0;
    int gate_=-1;
    int exceptions_;
    std::optional<uint32_t> result_;
    std::string name_;
    std::optional<PromptDescription> description_;
    bool compact_=false;
    GxPromptCheckpoint checkpoint_{};
};
struct NoPromptScope {};
template<uint32_t entry> auto prompt_scope(ppc::Ctx& c) {
    if constexpr(entry==0x8038AEB0 || entry==0x8038AD94 || entry==0x80389B20 || entry==0x80394038 || entry==0x803B7CF0 || entry==0x8024F280 || entry==0x801EC3AC || entry==0x801F8308 || entry==0x801F8224 || entry==0x80233A40)
        return PromptScope(c,entry);
    else return NoPromptScope{};
}
}
