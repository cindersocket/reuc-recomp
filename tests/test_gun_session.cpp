// The light guns' part of a player's game (GunSession) against a small model of what the players would say, on random events: guns come and go, are used and sent away, missions begin
// and end, menus open, calibrations start and are broken off. The guns are simulated and their threads real, so each event gets the time it needs; the argument is the seed.
#include "check.h"
#include "coop_session.h"
#include "fake_light_gun.h"
#include "gun_session.h"
#include "host_input.h"
#include "native_input.h"
#include <cstdlib>
#include <functional>
#include <random>
using namespace uc;
namespace {
struct Rig {
    FakeUsb usb; NativeInput first,second; HostInput host;
    CoopSession coop{{first,second,nullptr,{},nullptr},true};
    GunSession guns; CoopSession::Frame play; GunSession::Frame frame; GunSettings settings;
    unsigned used=0,left=0; bool menu=false; std::vector<bool> menus;   // menus: what a calibration did to the port's menu
    explicit Rig(bool enabled) : guns({first,second,coop,host},enabled,[this] { return std::make_unique<FakeTransport>(usb); }) {
        input_hle_init(&first,&second); input_hle_set_second_connected(false);
        for(auto* input:{&first,&second}) { input->extent(1000,1000); input->focus(true); input->consume(); }
        frame.screen={0,0,1000,1000,0,0,1000,1000,1000,1000}; frame.active=true; mission(false);
    }
    void mission(bool on) { play.in_gameplay=play.game_in_play=on; for(auto* input:{&first,&second}) input->context(on ? InputContext::gameplay : InputContext::menu); }
    void step() {   // the main loop
        play.in_gameplay=play.game_in_play && !menu; frame.active=!menu && !guns.calibrating();
        coop.tick(play);
        const auto changed=guns.update(frame,settings);
        used+=changed.used; left+=changed.left;
        if(changed.menu) { CHECK(changed.calibration); menu=*changed.menu; menus.push_back(menu); }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    bool settles(const std::function<bool()>& done) { return until([&] { step(); return done(); }); }
    bool mouse_reaches_game() {
        SDL_Event e{}; first.consume_actions();
        for(const bool down:{true,false}) { e.type=down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP; e.button.button=SDL_BUTTON_RIGHT; e.button.down=down; host.event(e,first,true); }
        return first.consume_actions().pressed!=0;
    }
    void press(uint64_t gun,unsigned buttons) { usb.use(gun,500,500,0); usb.use(gun,500,500,buttons); usb.use(gun,500,500,0); }
};
constexpr unsigned kTrigger=1u<<unsigned(GunButton::trigger),kFront=1u<<unsigned(GunButton::front);
struct Model {
    std::array<uint64_t,2> gun{};      // 0: not plugged in
    bool mission=false,joined=false,away=false,two_players=false;   // two_players: the game was started with, or has seen, a second one
    void settle() {
        if(!gun[1]) joined=away=false;
        else if(!joined && !away && (!mission || two_players)) joined=true;
        two_players|=joined;
    }
};
void random_play(unsigned seed) {
    std::mt19937 r(seed); Rig rig(true); Model model; unsigned calibrations=0,sent_away=0,refused=0;
    for(int event=0;event<60;++event) {
        const unsigned n=r()%2;
        const auto what=r()%10;
        if(what<3) {
            if(model.gun[n]) { rig.usb.unplug(model.gun[n]); model.gun[n]=0; } else { model.gun[n]=rig.usb.plug(uint16_t(0x5750+n),r()%2); rig.usb.use(model.gun[n],500,500,0); }
        } else if(what==3) { model.mission=!model.mission; rig.mission(model.mission); }
        else if(what==4 && model.joined) {   // "Disconnect the second player", in a menu or over a mission
            rig.guns.second_disconnected(); rig.coop.release_second(); model.joined=false; model.away=true; ++sent_away;
            if(!model.mission) model.two_players=false;
        } else if(what==5 && model.gun[1]) {
            rig.press(model.gun[1],kFront);
            if(model.away && (!model.mission || model.two_players)) model.away=false; else refused+=model.away;
        } else if(what==6 && model.gun[0]) {
            for(int i=0;i<300;++i) rig.step();   // a gun just found is still being switched over
            const unsigned before=rig.used; rig.first.consume_actions(); rig.press(model.gun[0],kTrigger);
            CHECK(rig.settles([&] { return rig.used>before; })); CHECK(rig.first.consume_actions().pressed!=0);
        } else if(what>=7 && !model.mission && (model.gun[0] || model.gun[1])) {   // a calibration, from the menu or by holding the front button on the title screen, broken off at once
            for(int i=0;i<700;++i) rig.step();   // the guns are controllers by now
            const bool from_menu=r()%2; rig.menus.clear(); const uint64_t by=model.gun[model.gun[0] ? 0 : 1];
            if(from_menu) { rig.menu=true; rig.step(); rig.guns.start_calibration(true); }
            else {
                rig.frame.title=true; CHECK(rig.settles([&] { return rig.guns.overlay(); })); CHECK(!rig.guns.calibrating());
                rig.usb.use(by,500,500,0); rig.usb.use(by,500,500,kFront);
                if(by==model.gun[1]) model.away=false;   // the front button also brings a gun back that was sent away
            }
            CHECK(rig.settles([&] { return rig.guns.calibrating(); })); CHECK(rig.guns.overlay() && !rig.menu);
            rig.guns.start_calibration(!from_menu);   // one is running: changes nothing
            rig.usb.use(by,500,500,0); rig.guns.cancel_calibration();
            CHECK(rig.settles([&] { return !rig.guns.calibrating(); })); rig.frame.title=false; rig.step();
            CHECK(rig.menus==(from_menu ? std::vector<bool>{false,true} : std::vector<bool>{}) && rig.menu==from_menu); rig.menu=false; ++calibrations;
            CHECK(!rig.guns.overlay());
        }
        const auto right=[&] { return rig.guns.first_plays()==(model.gun[0]!=0) && rig.guns.status().players[1].plays()==(model.gun[1]!=0) && rig.coop.second_is_gun()==model.joined; };
        model.settle();
        if(!rig.settles(right)) std::fprintf(stderr,"seed %u, event %d (%u): guns %d %d, mission %d, joined %d, away %d, two players %d; the session: %d %d, joined %d\n",seed,event,unsigned(what),model.gun[0]!=0,model.gun[1]!=0,model.mission,
            model.joined,model.away,model.two_players,rig.guns.first_plays(),rig.guns.status().players[1].plays(),rig.coop.second_is_gun());
        CHECK(right()); for(int i=0;i<30;++i) { rig.step(); CHECK(right()); }   // and it stays so
        CHECK(rig.mouse_reaches_game()==!model.gun[0]);
        CHECK(input_hle_second_connected()==model.two_players);
        for(const bool last:{false,true}) {
            CHECK(rig.guns.holds(0,last)==last && rig.guns.holds(1,last)==model.joined && rig.guns.chooses(0,last)==last);
            CHECK(rig.guns.chooses(1,last)==(model.gun[1]!=0));   // also one that was sent away: it can still choose its settings
        }
        CHECK(rig.guns.enabled() && rig.guns.supported() && !rig.guns.calibrating() && rig.used>=rig.left);
    }
    std::printf("seed %u: %u calibrations, %u sent away, %u came back too early\n",seed,calibrations,sent_away,refused);
    CHECK(calibrations && sent_away);
}
void network() {   // nothing is offered, the guns drive themselves
    Rig rig(true); rig.frame.network=rig.frame.title=true; const auto gun=rig.usb.plug(0x5750,false); rig.usb.use(gun,500,500,0);
    for(int i=0;i<700;++i) { rig.step(); CHECK(!rig.guns.overlay()); }
    rig.usb.use(gun,500,500,kFront); for(int i=0;i<1700;++i) { rig.step(); CHECK(!rig.guns.calibrating()); }
    std::lock_guard lock(rig.usb.mutex); CHECK(!rig.usb.guns.at(gun).driven);
}
void switched_off() {
    Rig rig(false); rig.frame.title=true; rig.usb.plug(0x5750,false);
    for(int i=0;i<300;++i) rig.step();
    rig.guns.start_calibration(true); rig.guns.cancel_calibration(); rig.guns.capture_sink({}); rig.step();
    CHECK(!rig.guns.enabled() && !rig.guns.supported() && !rig.guns.overlay() && !rig.guns.calibrating() && !rig.guns.first_plays() && !rig.guns.holds(0,true) && !rig.guns.chooses(1,true) && !rig.guns.magazine_out(0));
    CHECK(rig.guns.status()==GunStatus{} && !rig.used && rig.menus.empty() && rig.mouse_reaches_game() && !rig.usb.open);
}
void the_window_and_the_targets() {   // on a monitor of its own the full screen shows them all; a window only where they lie inside it
    std::mt19937 r(3);
    for(int i=0;i<20000;++i) {
        GunScreen s; s.display_x=float(int(r()%4000)-2000); s.display_y=float(int(r()%2000)-1000); s.display_w=float(800+r()%3000); s.display_h=float(600+r()%2000);
        s.window_x=s.display_x; s.window_y=s.display_y; s.window_w=s.display_w; s.window_h=s.display_h; CHECK(gun_targets_fit(s));
        s.window_w*=float(10+r()%80)/100; if(r()%2) s.window_x+=s.display_w-s.window_w; CHECK(!gun_targets_fit(s));
    }
}
}
int main(int argc,char** argv) {
    const unsigned seed=argc>1 ? unsigned(std::atoi(argv[1])) : 1;
    random_play(seed);
    if(seed==1) { network(); switched_off(); the_window_and_the_targets(); }
}
