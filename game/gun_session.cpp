#include "gun_session.h"
#include "coop_session.h"
#include "host_input.h"
#include "native_input.h"
#include <cstdio>
namespace uc {
GunSession::GunSession(Parts parts,bool enabled,LightGunInput::Opener opener) : parts_(parts) { if(enabled) guns_.emplace(std::move(opener)); }
bool GunSession::holds(unsigned player,bool first_uses_gun) const { return guns_ && (player ? parts_.coop.second_is_gun() : first_uses_gun); }
bool GunSession::chooses(unsigned player,bool first_uses_gun) const {
    if(!guns_ || !player || parts_.coop.status().joined) return holds(player,first_uses_gun);
    return guns_->status().players[1].plays();
}
void GunSession::second_disconnected() { sent_away_=parts_.coop.second_is_gun(); }
void GunSession::start_calibration(bool from_menu) {
    if(!guns_ || calibrating_) return;
    from_menu_=from_menu;
    guns_->calibrate(gun_targets_fit(view_));
    std::fprintf(stderr,"[lightgun] calibration started from %s\n",from_menu ? "the menu" : "the title screen");
}
GunSession::Changes GunSession::update(const Frame& frame,const GunSettings& settings) {
    Changes changes;
    if(!guns_) return changes;
    auto& coop=parts_.coop;
    const auto play=[](NativeInput& of) { return LightGunInput::Player{&of,of.current_context()==InputContext::gameplay}; };
    view_=frame.screen;
    if(frame.whole_monitor) { view_.display_x=view_.window_x; view_.display_y=view_.window_y; view_.display_w=view_.window_w; view_.display_h=view_.window_h; }
    const auto status=guns_->status();
    if(status.players[0].plays()!=first_plays_) {
        first_plays_=!first_plays_; parts_.host.ignore_mouse(first_plays_,parts_.first);
        std::fprintf(stderr,"[lightgun] the first player's gun %s\n",first_plays_ ? "is there: it aims, the mouse is ignored" : "is gone: the mouse aims");
        if(first_plays_) coop.gun_used();
        (first_plays_ ? changes.used : changes.left)=true;
    }
    if(!status.players[1].present) { coop.gun_left(); sent_away_=false; }
    // As with the original's second controller: while it is connected the game has a second pointer in its menus, either player can choose there, and who picks a character plays.
    if(status.players[1].plays() && !sent_away_ && !coop.status().joined && !coop.pending().asking && coop.gun_joins())
        std::fprintf(stderr,"[lightgun] the second player's gun is there: the game has a second pointer\n");
    if(coop.second_is_gun()) sent_away_=false;
    guns_->ammo(!frame.network,frame.ammo);
    guns_->offer_calibration(!frame.network && frame.title);
    guns_->update({play(parts_.first),coop.second_is_gun() ? play(parts_.second) : LightGunInput::Player{}},frame.active,frame.screen,settings,
        [&] { return coop.gun_joins() ? play(parts_.second) : LightGunInput::Player{}; });
    if(guns_->take_hold()) start_calibration(false);
    const auto calibration=guns_->calibration();
    const bool running=calibration.view.stage!=GunCalibrationStage::idle,shown=running || calibration.offered;
    changes.calibration=running!=calibrating_ || shown!=overlay_;
    if(running!=calibrating_ && from_menu_) changes.menu=!running;
    if(!running && calibrating_) {
        from_menu_=false;
        std::fprintf(stderr,"[lightgun] calibration ended: gun 1 %u, gun 2 %u\n",unsigned(calibration.view.results[0]),unsigned(calibration.view.results[1]));
    }
    calibrating_=running; overlay_=shown;
    if(guns_->activity(0)!=activity_) { activity_=guns_->activity(0); coop.gun_used(); changes.used=true; }
    return changes;
}
}
