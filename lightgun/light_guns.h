#pragma once
#include "light_gun.h"
#include "light_gun_rack.h"
#include "light_gun_transport.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
namespace lightgun {
// Where the gun's picture is: the gun aims at the whole monitor (its sensors sit at the monitor's corners), the game may fill only a window of it. All in SDL's points.
struct GunScreen { float display_x=0,display_y=0,display_w=1,display_h=1,window_x=0,window_y=0,window_w=1,window_h=1; uint32_t pixels_w=1,pixels_h=1; };
std::array<float,2> gun_window_pixel(const GunScreen&,float x,float y);   // x/y 0..1 of the monitor -> a pixel of the window, held inside it
bool gun_targets_fit(const GunScreen&);   // the calibration's targets sit at fixed places of the monitor: does the window show all of them?
// The game's side of one gun: what a player does with it, on the thread that calls update().
struct GunSink {
    virtual ~GunSink()=default;
    virtual void magazine(bool out)=0;                    // before every button and at the end of a turn: true while the gun has no magazine and cannot fire
    virtual void button(GunButton,bool down)=0;           // never twice the same way
    virtual void aim(const GunScreen&,float x,float y,uint64_t now_ns)=0;   // 0..1 of the monitor; gun_window_pixel() has the pixel of the window
    virtual void lift()=0;                                // the next aim is a new start, not a movement
    virtual void stick(float x,float y)=0;                // -1, 0 or 1: x right, y down
    virtual void reload()=0;                              // once per reload, whichever way the player does it
    virtual void reset()=0;                               // the gun stops playing for this player; everything held was let go before
};
// The light guns: a thread reads them, another sends their commands (each takes a tenth of a second), and update() hands what arrived to the players' GunSink from the main loop.
class LightGuns {
public:
    using Opener=std::function<std::unique_ptr<GunTransport>()>;
    explicit LightGuns(Opener opener=open_gun_transport);
    ~LightGuns();   // puts a gun that was a mouse before back (GunRack::closing)
    LightGuns(const LightGuns&)=delete;
    LightGuns& operator=(const LightGuns&)=delete;
    struct Player { GunSink* input=nullptr; GunPlay play{}; };   // null: this gun plays for nobody (yet). play: gun_play()
    // Once per loop. active=false (a menu of the port, a pause, another window in front): the guns let go of everything. `joining`: called when the front button is pressed on the
    // second player's gun while it plays for nobody; returns the input it feeds from then on, or null.
    void update(std::array<Player,kGunPlayers> players,bool active,const GunScreen&,const GunOptions&,const std::function<Player()>& joining={});
    void ammo(bool drive,const std::array<GunAmmo,kGunPlayers>&);   // before update(): what the guns' slide and lights show; drive=false leaves both to the gun
    void capture_sink(std::function<void(GunButton)> sink) { capture_=std::move(sink); }   // from update(): the presses while the guns play for nobody, for the menu that assigns buttons
    void inject(unsigned player,const GunReport&,uint64_t now_ns);   // the test harness's gun: the same path as a real one's reports
    GunStatus status() const;
    bool supported() const { return supported_; }   // this system has a transport for the guns
    bool playing(unsigned player) const { return fed_[player]!=nullptr; }   // its gun feeds the game now (main thread)
    bool magazine_out(unsigned player) const { return state_[player].magazine_out(); }   // released and not struck home yet (main thread)
    // Calibration of the guns (gun_calibration.h). While it is active they feed no game, whatever update() is told.
    struct Calibration { GunCalibrationView view; std::array<std::array<float,2>,kGunPlayers> aim{}; std::array<bool,kGunPlayers> aimed{}; bool offered=false; float hold=0; bool operator==(const Calibration&) const=default; };   // aim: 0..1 of the monitor
    void calibrate(bool room=true);                // starts it for the guns that are there; room=false: the targets cannot be shown, only says so
    void cancel_calibration();
    void offer_calibration(bool on) { offer_=on; } // before update(): the title screen shows. Holding the front button starts it then, and that button does nothing else there
    Calibration calibration() const;
    bool calibrating() const { std::lock_guard lock(mutex_); return calibration_.active(); }
    bool take_hold() { return std::exchange(hold_done_,false); }   // held long enough: the caller starts it (main thread)
    uint64_t activity(unsigned player) const { return activity_[player]; }   // counts button presses handed on (main thread)
private:
    struct Timed { unsigned player; GunReport report; uint64_t ns; };
    void read();
    void send(unsigned player);
    std::array<bool,kGunPlayers> usable() const;    // with mutex_ held
    void calibration_report(uint64_t id,const GunReport&,uint64_t now_ns);
    void order(uint64_t now_ns);                    // with mutex_ held: what the guns need now goes to the senders
    void deliver(unsigned player,const Player&,const GunScreen&,uint64_t now_ns);
    Opener opener_;
    mutable std::mutex mutex_;
    GunRack rack_;                                  // under mutex_
    std::deque<Timed> reports_;                     // under mutex_
    std::array<std::deque<GunCommand>,kGunPlayers> commands_;   // under mutex_: a queue and a sender per gun, so that one gun's pause never delays the other's kick
    std::condition_variable wake_;
    GunOrders orders_;                              // under mutex_: what the guns are told
    GunTransport* transport_=nullptr;               // under mutex_: null until the reader has it
    std::atomic<bool> stop_{false};
    bool senders_done_=false;                       // under mutex_: nobody uses transport_ any more
    std::atomic<bool> supported_{false};
    bool settings_known_=false;                     // under mutex_: no gun is told anything before the first update()
    GunCalibration calibration_;                    // under mutex_
    std::array<uint32_t,kGunPlayers> pressed_{};    // under mutex_: the buttons as the guns last reported them, whoever has the guns: what is held when the calibration starts is no press
    std::array<GunReport,kGunPlayers> pointed_{};   // under mutex_
    std::array<uint64_t,kGunPlayers> pointed_at_{}; // under mutex_
    bool offer_=false,offered_=false,hold_done_=false; std::array<GunHold,kGunPlayers> hold_; std::array<bool,kGunPlayers> front_taken_{};   // main thread
    std::function<void(GunButton)> capture_; std::array<uint32_t,kGunPlayers> captured_{};   // main thread
    std::array<GunState,kGunPlayers> state_;
    std::array<GunSink*,kGunPlayers> fed_{};
    std::array<uint64_t,kGunPlayers> present_{};    // the gun's id, 0 for none
    std::array<uint64_t,kGunPlayers> activity_{};
    std::vector<GunOutput> out_;
    std::thread reader_;
    std::array<std::thread,kGunPlayers> senders_;
};
}
