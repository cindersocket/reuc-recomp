#include "prompt_hooks.h"
#include "prompt_bridge.h"
#include "gun_glyphs.h"
#include "gun_settings.h"
#include "game_input.h"
#include "test_state.h"
#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <set>
#include <cstdio>
namespace uc {
namespace {
PromptRegistry registry;
Bindings assignments;   // guest baton owns it; a menu change arrives through `pending`
Bindings pad_assignments=default_pad_bindings();   // the same for the gamepad table, shown while `device` is a gamepad
PromptDevice device;
std::mutex pending_mutex;
std::optional<Bindings> pending;
std::optional<std::pair<Bindings,PromptDevice>> pending_pad;
std::atomic<bool> has_pending{false};
std::array<std::atomic<int>,2> gun_hints{-1,-1};   // GunReloadHint per player, -1: no light gun
// The table the prompts are read from and the device they are drawn for.
const Bindings& shown() { return device.gamepad || device.wiimote || device.lightgun ? pad_assignments : assignments; }   // pad_assignments holds the table of the other device: the gamepad's or the Wii Remote's
std::atomic<int> gun_text{-1};   // a light gun's DeviceText, -1: the words for any controller, whatever the device
std::mutex page_mutex;
std::array<ControlPage,2> pages;
std::array<std::string,size_t(Action::count)> labels;
std::string look_label;
std::optional<std::pair<unsigned,uint8_t>> choice;
uint64_t setup_draws=0,configuration_drawn=0;   // drawings of the Controller Setup page; how many there were when Key Configuration was last drawn
// The control that turns the camera: four keys, a stick or the gun's hat.
std::vector<PhysicalInput> look_inputs(const Bindings& table,const PromptDevice& device,bool left_stick) {
    if(device.lightgun)return {{PhysicalKind::gun_button,kGunGlyphHatLook}};
    if(device.gamepad)return {{PhysicalKind::pad_axis,uint16_t(left_stick ? 1 : 5)}};
    std::vector<PhysicalInput> result;
    for(Action action:{Action::camera_left,Action::camera_up,Action::camera_down,Action::camera_right})
        for(const auto& binding:table[size_t(action)])if(binding.kind==BindingKind::physical) {result.push_back(binding.input);break;}
    return result;
}
// Key Configuration: the player's controls as a list.
std::vector<PromptLine> control_lines(const ControlPage& page) {
    std::vector<PromptLine> lines;
    const auto add=[&](std::initializer_list<Action> actions) {
        PromptLine line;line.label=labels[size_t(*actions.begin())];
        for(Action action:actions)for(const auto& binding:page.table[size_t(action)])
            if(binding.kind==BindingKind::physical && binding.modifiers.empty()) {line.inputs.push_back(binding.input);break;}
        if(!line.inputs.empty())lines.push_back(std::move(line));
    };
    add({Action::fire});add({Action::interact});
    if(page.gun_reload)lines.push_back({{{PhysicalKind::gun_button,*page.gun_reload}},labels[size_t(Action::reload)]});else add({Action::reload});
    add({Action::weapon_next});
    if(auto look=look_inputs(page.table,page.device,page.left_stick_looks);!look.empty())lines.push_back({std::move(look),look_label});
    if(page.device.lightgun && page.table[size_t(Action::knife)].empty() && page.table[size_t(Action::grenade)].empty()) {   // no controls of their own: the action button with a sweep, or with the trigger
        const auto& action=page.table[size_t(Action::interact)];const auto& fire=page.table[size_t(Action::fire)];
        if(!action.empty())lines.push_back({{action.front().input},labels[size_t(Action::knife)],false,true});
        if(!action.empty() && !fire.empty())lines.push_back({{action.front().input,fire.front().input},labels[size_t(Action::grenade)]});
    } else {add({Action::knife});add({Action::grenade});}
    add({Action::pause});
    return lines;
}
// The pictures of the original controllers on the two pages of the controller options.
std::optional<PromptDescription> option_picture(std::string_view layout,std::string_view pane) {
    std::lock_guard lock(page_mutex);
    PromptDescription result{Action::confirm,{},pages[0].device};
    if(layout.find("125")!=layout.npos) {
        if(pane!="keytype_1P" && pane!="keytype_2P")return {};
        const auto& page=pages[pane=="keytype_2P"];
        configuration_drawn=setup_draws;
        result.device=page.device;result.lines=control_lines(page);
    } else if(layout.find("121")!=layout.npos) {
        // Key Configuration opens over this page, which the game goes on drawing below a black picture; the port's pictures lie above everything, so they stay away meanwhile.
        if(pane=="tex_00")++setup_draws;
        if(configuration_drawn && setup_draws-configuration_drawn<=2)return {};
        if(pane=="tex_00")result.lines={{{},"",true}};
        else if(pane=="tex_10" || pane=="tex_11" || pane=="tex_12")
            result.lines={{look_inputs(pages[0].table,pages[0].device,pages[0].left_stick_looks),pane=="tex_10" ? "1P 2P" : pane=="tex_11" ? "1P" : "2P"}};
        else return {};
    } else return {};
    if(result.lines.empty())return {};
    return result;
}
bool initialized=false;
bool trace_owners=false;
std::set<std::string> owners_seen,decisions_seen;
uint32_t invalid_owners=0;
std::set<uint32_t> glyphs_seen;
uint32_t rejected_prompts=0,hidden_prompts=0;
// Tutorial pages pause gameplay but describe gameplay controls, so their prompts follow the gameplay bindings.
InputContext prompt_context(const ppc::Ctx& c) {
    const auto state=input_probe_snapshot(c,false);
    const auto context=game_input_context(state);
    return context==InputContext::menu && tutorial_page(state) ? InputContext::gameplay : context;
}
gx::Memory memory(const ppc::Ctx& c) {
    return {{reinterpret_cast<const std::byte*>(c.mem + 0),24u<<20},{reinterpret_cast<const std::byte*>(c.mem+0x10000000),64u<<20},{}};
}
}
void prompt_hooks_init(const Bindings& bindings,bool trace) {
    if(auto error=validate_bindings(bindings))throw std::invalid_argument(*error);
    registry={};assignments=bindings;pad_assignments=default_pad_bindings();device={};initialized=true;
    trace_owners=trace;owners_seen.clear();decisions_seen.clear();invalid_owners=0;glyphs_seen.clear();rejected_prompts=hidden_prompts=0;
}
void prompt_hooks_set_bindings(const Bindings& bindings) {
    if(auto error=validate_bindings(bindings))throw std::invalid_argument(*error);
    std::lock_guard lock(pending_mutex);pending=bindings;has_pending=true;
}
void prompt_hooks_set_gamepad(const Bindings& pad,const PromptDevice& next) {
    if(auto error=next.lightgun ? validate_gun_bindings(pad) : next.wiimote ? validate_wii_bindings(pad) : validate_pad_bindings(pad))throw std::invalid_argument(*error);
    std::lock_guard lock(pending_mutex);pending_pad=std::make_pair(pad,next);has_pending=true;
}
void prompt_hooks_set_gun_hint(unsigned player,std::optional<uint8_t> hint) { gun_hints.at(player).store(hint ? *hint : -1,std::memory_order_relaxed); }
void prompt_hooks_set_texts(std::optional<DeviceText> gun) { gun_text.store(gun ? int(*gun) : -1,std::memory_order_relaxed); }
void prompt_hooks_set_control_page(unsigned player,const ControlPage& page) { std::lock_guard lock(page_mutex);pages.at(player)=page; }
void prompt_hooks_set_labels(std::array<std::string,size_t(Action::count)> names,std::string look) { std::lock_guard lock(page_mutex);labels=std::move(names);look_label=std::move(look); }
std::optional<std::pair<unsigned,uint8_t>> prompt_hooks_take_choice() { std::lock_guard lock(page_mutex);return std::exchange(choice,std::nullopt); }
struct PromptSnapshot { PromptRegistry registry; Bindings assignments,pad_assignments; PromptDevice device; };
std::shared_ptr<const PromptSnapshot> prompt_checkpoint() {
    return std::make_shared<PromptSnapshot>(PromptSnapshot{registry,assignments,pad_assignments,device});
}
void prompt_restore(const PromptSnapshot& saved) { registry=saved.registry; assignments=saved.assignments; pad_assignments=saved.pad_assignments; device=saved.device; }
// The menus' line of buttons ("OK : A  Back : B"), which 80240A20 is about to draw from the template at +628 of its object: a gun's picture is wider than the letter it stands for.
static void button_line(ppc::Ctx& c,uint32_t object) {
    static constexpr std::string_view kLetter="%s : %s",kGun="%s :    %s    ";
    const bool gun=device.lightgun && gun_text.load(std::memory_order_relaxed)>=0;
    const std::string_view from=gun ? kLetter : kGun,to=gun ? kGun : kLetter;
    for(size_t i=0;i<=from.size();++i)if(ppc::rd8(c,object+628+uint32_t(i))!=(i<from.size() ? uint8_t(from[i]) : 0))return;   // already so, or another language's
    for(size_t i=0;i<=to.size();++i)ppc::wr8(c,object+628+uint32_t(i),i<to.size() ? uint8_t(to[i]) : 0);
}
PromptScope::PromptScope(ppc::Ctx& c,uint32_t entry):c_(c),entry_(entry),exceptions_(std::uncaught_exceptions()) {
    if(!initialized || !c.mem)return;
    if(entry==0x801F8308) {   // the control type of player r4; only the Key Configuration page (80233950, 8023396C) hears of a choice
        result_=0;
        if(c.lr==0x80240A90)button_line(c,c.r[31]);
        if(c.lr==0x80233950 || c.lr==0x8023396C) {std::lock_guard lock(page_mutex);result_=pages[c.r[4]==1].choice;}
        return;
    }
    if(entry==0x801F8224) {c.r[5]=0;return;}   // what the save keeps as the control type: the first
    if(entry==0x80233A40) {   // the page lights the button r5 of player r4: when it opens and after a press
        const unsigned player=c.r[4]==1;
        if(c.lr==0x802339DC)c.r[29]=0;   // a press: the caller's button number. The third one would go on to ask for a Nunchuk
        std::lock_guard lock(page_mutex);
        auto& page=pages[player];
        if(c.r[5]>2 || !page.offered[c.r[5]])c.r[5]=page.choice;
        else if(c.r[5]!=page.choice) {page.choice=uint8_t(c.r[5]);choice=std::pair(player,page.choice);}
        return;
    }
    if(has_pending.exchange(false)) {
        std::lock_guard lock(pending_mutex);
        if(pending)assignments=std::move(*pending);pending.reset();
        if(pending_pad) {pad_assignments=std::move(pending_pad->first);device=pending_pad->second;}pending_pad.reset();
    }
    if(entry==0x801EC3AC) {   // the game looks a text up: r4 = its id
        const int gun=gun_text.load(std::memory_order_relaxed);   // the words follow the pictures
        if(gun>=0)c.r[4]=device_text_id(c.r[4],device.lightgun ? (gun_text_fits(c.r[4],shown()) ? DeviceText(gun) : DeviceText::gun_moved) : device.gamepad || device.wiimote ? DeviceText::any : DeviceText::mouse);
        return;
    }
    if(entry==0x8024F280) {object_=c.r[3];gate_=test_state_skip_tutorial(c);return;}   // original tutorial opener, r3 = tutorial object
    if(entry==0x8038AD94) {registry.unregister_layout(c.r[3]);return;}
    if(entry==0x80389B20) {registry.unregister_pane(c.r[3]);return;}
    if(entry==0x8038AEB0) {
        registry.unregister_layout(c.r[3]);
        if(c.lr!=0x80047CB0)return;
        try {
            const auto header=memory(c).read(c.r[4],16);
            if(header[0]!=std::byte{'R'} || header[1]!=std::byte{'L'} || header[2]!=std::byte{'Y'} || header[3]!=std::byte{'T'} || header[6]!=std::byte{0} || header[7]!=std::byte{8})return;
            const auto bytes=memory(c).read(c.r[29],64);
            const auto end=std::find(bytes.begin(),bytes.end(),std::byte{});
            if(end==bytes.end())return;
            name_.assign(reinterpret_cast<const char*>(bytes.data()),size_t(end-bytes.begin()));object_=c.r[3];
        } catch(const gx::Error&) {return;} // SDK profile mismatch leaves the original layout unchanged.
    } else if(entry==0x803B7CF0) {
        // CharWriter::Print(u16) from both TextWriterBase instantiations; PrintGlyph emits one quad.
        const uint16_t code=uint16_t(c.r[4]);
        if(code<0x391 || code>0x3A9 || (c.lr!=0x803BA238 && c.lr!=0x803BC138))return;
        const auto state=input_probe_snapshot(c,false);
        // Tutorial pages pause gameplay but describe gameplay controls.
        const bool menu=game_input_context(state)==InputContext::menu && !tutorial_page(state);
        const auto actions=glyph_actions(code,menu);
        if(trace_owners && glyphs_seen.size()<64 && glyphs_seen.insert(code|uint32_t(menu)<<16).second)
            std::fprintf(stderr,"[prompt-glyph] U+%04X menu %u covered %u caller %08X\n",code,menu,!actions.empty(),c.lr);
        if(actions.empty())return;
        if(code==0x398) {   // the look control
            bool left;{std::lock_guard lock(page_mutex);left=pages[0].left_stick_looks;}
            auto inputs=look_inputs(shown(),device,left);
            if(inputs.empty())return;
            inputs.resize(1);
            description_=PromptDescription{actions[0],{},device};description_->lines={{std::move(inputs),""}};
        } else description_=actions.size()==1 ? primary_prompt(shown(),{actions[0]},device) : primary_prompt(shown(),{actions[0],actions[1]},device);
        compact_=true;checkpoint_=gx_prompt_checkpoint();
    } else if(entry==0x80394038 && c.lr==0x8038BD1C) {
        if(trace_owners && owners_seen.size()<256) {
            try {
            if(const auto layout=registry.layout_name(memory(c),c.r[28])) {
                const auto picture=memory(c).read(c.r[28],0xEC);
                const auto bytes=picture.subspan(0xB8,16);
                const auto end=std::find(bytes.begin(),bytes.end(),std::byte{});
                const std::string pane(reinterpret_cast<const char*>(bytes.data()),size_t(end-bytes.begin()));
                if(owners_seen.insert(*layout+":"+pane).second)std::fprintf(stderr,"[pane-owner] layout %s pane %s object %08X\n",layout->c_str(),pane.c_str(),c.r[28]);
            }
            } catch(const gx::Error& error) {if(++invalid_owners<=4)std::fprintf(stderr,"[pane-owner] unreadable picture: %s\n",error.what());}
        }
        if(trace_owners && decisions_seen.size()<256) {
            try {
                if(const auto layout=registry.layout_name(memory(c),c.r[28]); layout && layout->starts_with("ACT_")) {
                    const auto picture=memory(c).read(c.r[28],0xEC);
                    const auto bytes=picture.subspan(0xB8,16);
                    const std::string pane(reinterpret_cast<const char*>(bytes.data()),size_t(std::find(bytes.begin(),bytes.end(),std::byte{})-bytes.begin()));
                    const auto context=prompt_context(c);
                    const auto found=registry.actions(memory(c),c.r[28],context);
                    std::string actions;for(Action action:found)actions+=std::to_string(int(action))+",";
                    if(decisions_seen.insert(*layout+":"+pane+":"+std::to_string(unsigned(context))+":"+actions).second)
                        std::fprintf(stderr,"[prompt-decision] layout %s pane %s context %u actions %s\n",layout->c_str(),pane.c_str(),unsigned(context),actions.empty() ? "-" : actions.c_str());
                }
            } catch(const gx::Error&) {}
        }
        if(gun_hints[0].load(std::memory_order_relaxed)>=0 || gun_hints[1].load(std::memory_order_relaxed)>=0) {   // the "reload" beside the sight of an empty weapon
            try {
                if(const auto layout=registry.layout_name(memory(c),c.r[28]); layout && layout->starts_with("RLD")) {
                    const auto bytes=memory(c).read(c.r[28],0xEC).subspan(0xB8,16);
                    const std::string pane(reinterpret_cast<const char*>(bytes.data()),size_t(std::find(bytes.begin(),bytes.end(),std::byte{})-bytes.begin()));
                    const int hint=pane=="hot_1P" ? gun_hints[0].load(std::memory_order_relaxed) : pane=="hot_2P" ? gun_hints[1].load(std::memory_order_relaxed) : -1;
                    if(hint>=0 && game_input_context(input_probe_snapshot(c,false))==InputContext::gameplay) {   // a page or a menu lies over the game's "reload", the port's pictures would lie over the page
                        description_=PromptDescription{Action::reload,{},{}};description_->device.lightgun=true;description_->gun_hint=uint8_t(hint);
                        checkpoint_=gx_prompt_checkpoint();
                    }
                    return;
                }
            } catch(const gx::Error&) {}
        }
        try {
            if(const auto layout=registry.layout_name(memory(c),c.r[28]); layout && (layout->find("121")!=layout->npos || layout->find("125")!=layout->npos)) {
                const auto bytes=memory(c).read(c.r[28],0xEC).subspan(0xB8,16);
                description_=option_picture(*layout,std::string_view(reinterpret_cast<const char*>(bytes.data()),size_t(std::find(bytes.begin(),bytes.end(),std::byte{})-bytes.begin())));
                if(description_) {checkpoint_=gx_prompt_checkpoint();return;}
            }
        } catch(const gx::Error&) {}
        const auto qte_actions=registry.actions(memory(c),c.r[28],InputContext::qte);
        if(qte_actions.empty())return;
        game_input_note_qte_prompt(qte_actions);   // auto QTE answers what is drawn; the guest draws on every step, replays included
        if(tutorial_page(input_probe_snapshot(c,false))) {   // the page lies over the scene and its prompts, the port's picture would lie over the page's words: neither is drawn
            description_=PromptDescription{qte_actions[0],{},device};description_->hidden=true;checkpoint_=gx_prompt_checkpoint();
            if(trace_owners && hidden_prompts++<64)std::fprintf(stderr,"[prompt-hidden] action %d under a tutorial page\n",int(qte_actions[0]));
            return;
        }
        const auto found=registry.actions(memory(c),c.r[28],prompt_context(c));
        if(found.size()==1)description_=primary_prompt(shown(),{found[0]},device);   // the first assigned input only, never "X or Y"
        else if(found.size()==2)description_=chord_prompt(shown(),found[0],found[1],device);
        if(description_)checkpoint_=gx_prompt_checkpoint();
    }
}
PromptScope::~PromptScope() noexcept(false) {
    if(entry_==0x8024F280) {test_state_unskip_tutorial(c_,object_,gate_);return;}   // also while unwinding: the gate byte belongs to the game
    if(std::uncaught_exceptions()!=exceptions_)return;
    if(result_) {c_.r[3]=*result_;return;}
    if(entry_==0x8038AEB0 && object_ && c_.r[3])registry.register_layout(memory(c_),object_,name_);
    if(!description_ || gx_prompt_attach(checkpoint_,*description_,compact_))return;
    if(trace_owners && rejected_prompts<16) {
        ++rejected_prompts;const auto now=gx_prompt_checkpoint();
        std::fprintf(stderr,"[prompt-reject] entry %08X list %08X->%08X recorded %zu->%zu batch %llu->%llu draws %zu->%zu producer %08X->%08X\n",entry_,checkpoint_.list,now.list,checkpoint_.recorded,now.recorded,
            (unsigned long long)checkpoint_.batch,(unsigned long long)now.batch,checkpoint_.draw,now.draw,checkpoint_.producer,now.producer);
    }
}
}
