#pragma once
#include "light_gun.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <vector>
namespace lightgun {
// Calibrating the RS3 light guns: the gun works its calibration out by itself and keeps it. It wants to be in mouse mode, to be shot at four targets of the whole monitor, and to be
// told after each shot which one it was. Those bytes do not go over the serial port: the gun watches how often its USB name strings are read. No I/O and no clock here.
enum class GunRead:uint8_t { shift,set };              // reading the maker's string shifts the gun's 8-bit register to the left, reading the product's string sets its lowest bit
std::vector<GunRead> gun_calibration_reads(uint8_t byte);   // brings a register with a clear lowest bit to `byte`
std::vector<GunRead> gun_register_clear();
constexpr uint16_t kGunStringLanguage=0x0407;          // the reads ask for this language: systems answer for US English (0x0409) from memory, and then the gun counts nothing
constexpr unsigned kGunReadGapMs=10;                   // after each read
// The only bytes the game ever sends. A cancelled gun keeps its old calibration.
constexpr std::array<uint8_t,4> kGunShotByte{0xB0,0xB2,0xB4,0xB6};
constexpr uint8_t kGunSaveByte=0xB8,kGunCancelByte=0xBA;
constexpr std::array<std::array<float,2>,4> kGunTargets{{{.5f,.5f},{.1f,.1f},{.9f,.9f},{.9f,.1f}}};   // 0..1 of the monitor, in the order of the bytes

// idle; ready: this player's turn, the trigger begins; opening: the gun is made ready; aim: a target is up; saving: the gun writes; check: every gun is a controller again, the players see
// where they point; no_room: the picture does not cover the monitor, so the targets could not be shown.
enum class GunCalibrationStage:uint8_t { idle,ready,opening,aim,saving,check,no_room };
enum class GunCalibrationResult:uint8_t { none,saved,skipped,timed_out,unplugged,failed };
struct GunCalibrationView {
    GunCalibrationStage stage=GunCalibrationStage::idle;
    unsigned player=0,target=0,seconds=0;               // target 0..3; seconds left for this gun (aim)
    std::array<GunCalibrationResult,kGunPlayers> results{};
    bool operator==(const GunCalibrationView&) const=default;
};
struct GunCalibrationOrder {
    enum class Kind:uint8_t { mouse,clear,byte,kick,back } kind=Kind::mouse;   // mouse: command ZM; kick: the slide, as for a shot; back: this gun is the game's again (controller mode and all it was told before)
    unsigned player=0; uint8_t byte=0;
    unsigned turn=0;                                                      // for finished()
    bool answered() const { return kind!=Kind::back && kind!=Kind::kick; }   // finished() is called for it
    bool operator==(const GunCalibrationOrder&) const=default;
};
constexpr uint64_t kGunCalibrationWait=60000000000ull;   // a turn nobody takes ends the whole thing
constexpr uint64_t kGunCalibrationLimit=30000000000ull;  // for the four shots
constexpr uint64_t kGunFirstShot=600000000ull,kGunNextShot=200000000ull;   // no shot counts sooner: the pull before it is still in the gun's hand
constexpr uint64_t kGunSaveDelay=300000000ull,kGunSaveTime=3000000000ull;
constexpr uint64_t kGunRestartTime=10000000000ull;       // a gun that has saved starts anew: it leaves the USB after 0.2 s and is back 3 s later (measured)
constexpr uint64_t kGunCheckTime=20000000000ull;
class GunCalibration {
public:
    void start(std::array<bool,kGunPlayers> present,uint64_t now_ns);   // the guns of players 1 and 2 that are there, one after the other
    void no_room(uint64_t now_ns);                                      // only the message
    void trigger(unsigned player,uint64_t now_ns);                      // pulled just now; a shot at a target, or one of the check, is answered with a kick
    void front(unsigned player,uint64_t now_ns);                        // the front button: skips a turn, ends the check
    void cancel(uint64_t now_ns);                                       // everything ends; a gun that is saving finishes first
    void finished(unsigned turn,bool ok,uint64_t now_ns);               // an order of this turn was carried out, or not
    std::vector<GunCalibrationOrder> tick(uint64_t now_ns,std::array<bool,kGunPlayers> present);   // what is to be done now, in this order
    bool active() const { return view_.stage!=GunCalibrationStage::idle; }
    bool has_mouse(unsigned player) const { return taken_ && view_.player==player; }               // this gun is out of the game's hands
    const GunCalibrationView& view() const { return view_; }
private:
    void next(uint64_t now_ns);
    void end(GunCalibrationResult,uint64_t now_ns);
    void order(GunCalibrationOrder::Kind,uint8_t byte=0);
    GunCalibrationView view_;
    std::array<bool,kGunPlayers> waiting_{};
    std::vector<GunCalibrationOrder> out_;
    uint64_t since_=0,accept_=0,limit_=0;
    unsigned unanswered_=0,turn_=0;     // orders under way; counts the turns, so that a late answer to an old one is told apart
    bool taken_=false,begun_=false;     // begun_: the gun got a calibration byte and no save yet, so it has to be told that nothing comes of it
    bool stopping_=false,save_sent_=false,away_=false;   // away_: gone after the save, to come back
};
// The hold of the front button that starts it on the title screen. Pushing the stick meanwhile is the gun's own mode switch: that is no hold.
constexpr uint64_t kGunHoldTime=1500000000ull;
class GunHold {
public:
    void feed(const GunReport&,uint64_t now_ns);
    void reset() { from_=0; down_=true; }              // a button held since before is no hold
    float progress(uint64_t now_ns) const { return from_ ? std::min(1.f,float(double(now_ns-from_)/double(kGunHoldTime))) : 0.f; }
private:
    uint64_t from_=0; bool down_=true;
};
}
