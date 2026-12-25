#pragma once
#include "light_gun_input.h"
#include <array>
#include <cstdint>
#include <optional>
namespace uc {
class CoopSession;
class HostInput;
// The light guns in a player's game: whom each gun plays for, when the mouse rests, and how a calibration takes over and hands back. The first player's gun is theirs from the moment
// it is found to the moment it is unplugged; the second player's joins by itself, under CoopSession's rules. The main loop brings the facts (Frame) and carries out the answers; this
// class calls neither the game nor the renderer.
// `enabled=false` (the Steam Deck's menu, demos, deterministic and headless runs) makes every call a no-op: no gun is looked for.
class GunSession {
public:
    struct Parts { NativeInput& first; NativeInput& second; CoopSession& coop; HostInput& host; };
    GunSession(Parts,bool enabled,LightGunInput::Opener opener=open_gun_transport);
    GunSession(const GunSession&)=delete;
    GunSession& operator=(const GunSession&)=delete;
    struct Frame {
        GunScreen screen;
        bool whole_monitor=false;       // take the window for the whole monitor when the targets are shown (a harness run, whose window never is)
        bool active=false;              // the game gets input: no menu of the port, no pause, the window is in front
        bool network=false;             // network play: slide and lights stay the gun's own, and nothing is calibrated
        bool title=false;               // the game's title screen shows: a calibration is offered there
        std::array<GunAmmo,kGunPlayers> ammo{};
    };
    struct Changes {
        bool used=false;                // the first player used the gun: the prompts are the gun's
        bool left=false;                // the first player's gun is gone
        bool calibration=false;         // calibrating() or overlay() is another one than before
        std::optional<bool> menu;       // a calibration started from the port's menu: closes it, and opens it again at the end
    };
    Changes update(const Frame&,const GunSettings&);   // once per loop, after CoopSession::tick()
    bool enabled() const { return guns_.has_value(); }
    bool supported() const { return guns_ && guns_->supported(); }   // this system has a transport for the guns
    GunStatus status() const { return guns_ ? guns_->status() : GunStatus{}; }
    bool first_plays() const { return first_plays_; }   // the first player's gun is there and works: the mouse is ignored in the game
    // Who has a gun in their hand. The first player may have used something else since: `first_uses_gun` is the caller's knowledge.
    bool holds(unsigned player,bool first_uses_gun) const;
    bool chooses(unsigned player,bool first_uses_gun) const;   // the same in the game's menus, where a second gun counts before its player has joined
    bool magazine_out(unsigned player) const { return guns_ && guns_->magazine_out(player); }
    void second_disconnected();         // before CoopSession::release_second() on the player's command: the gun stays out until its front button or until it is plugged in again
    void start_calibration(bool from_menu);
    void cancel_calibration() { if(guns_) guns_->cancel_calibration(); }
    bool calibrating() const { return calibrating_; }   // as of the last update(): the game stands still and gets no input
    bool overlay() const { return overlay_; }           // the calibration's screen or its offer on the title screen has something to show
    LightGunInput::Calibration calibration() const { return guns_ ? guns_->calibration() : LightGunInput::Calibration{}; }
    const GunScreen& view() const { return view_; }     // where the targets are shown, as of the last update()
    void capture_sink(std::function<void(PhysicalInput,bool)> sink) { if(guns_) guns_->capture_sink(std::move(sink)); }
private:
    Parts parts_;
    std::optional<LightGunInput> guns_;
    GunScreen view_;
    uint64_t activity_=0;
    bool first_plays_=false,sent_away_=false;
    bool calibrating_=false,overlay_=false,from_menu_=false;
};
}
