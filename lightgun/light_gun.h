#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>
namespace lightgun {
// The Retro Shooter RS3 Reaper light gun: what its USB reports say and what its controls mean to a game. No I/O (light_guns.h has the devices).
// The gun has two modes. As a mouse and keyboard it sends reports 1 and 2; as a controller only report 3, with every control and its real press length: the game uses that one.
constexpr uint16_t kGunVendor=0x0483,kGunFirstProduct=0x5750,kGunProducts=4;   // the switches on the gun choose player 1..4 = product 5750..5753
constexpr unsigned kGunPlayers=2;                                                // the players this library serves
// 0..3 for one of these guns, nullopt for any other device. 2 and 3 are guns the game cannot use.
std::optional<unsigned> gun_player(uint16_t vendor,uint16_t product);
enum class GunMode:uint8_t { unknown,mouse,controller };
// The controls as printed bits of report 3. strike: the palm strike that pushes the magazine in. front: the front button in front of the trigger guard, rear: the one behind it.
// both: front and rear pressed together, which GunState makes of them.
enum class GunButton:uint8_t { trigger,mag_release,front,strike,stick,rear,count,both=7 };   // 6 stays free for a game that keeps the reload in the same table
struct GunReport {
    GunMode mode=GunMode::unknown;
    bool blank=false;                 // every value zero: the gun sends one after a mode command whatever its mode was, so it says nothing about the mode
    bool aimed=false;                 // the report carries a position
    bool off=false;                   // position (0,0): the gun points off the screen (or the report followed a mode command)
    float x=0,y=0;                    // 0..1 of the screen the gun is set up on, y down
    uint32_t buttons=0;               // bit per GunButton
    std::array<int8_t,2> stick{};     // -1, 0, 1: x right, y down
    bool operator==(const GunReport&) const=default;
};
std::optional<GunReport> parse_gun_report(std::span<const uint8_t> report);   // the report id first; nullopt for a report that is none of the gun's

enum class GunReload:uint8_t { magazine,button };              // magazine: release, then strike; button: the strike alone
// Reload off the screen: not at all, by a shot there (the game sees to it), or by aiming there (a mode of the gun itself, commands ZA and ZB: the gun then sends the reload on its own).
enum class GunOffscreen:uint8_t { off,shoot,aim };
// What the player chooses. Which button does what is the game's own table: it tells the library only what GunPlay asks for.
struct GunOptions {
    std::array<GunReload,kGunPlayers> reload{};
    std::array<GunOffscreen,kGunPlayers> offscreen{};
    bool bottom_only=false;           // only the lower edge counts as off the screen; false: every edge
    uint32_t edge_size=5;             // percent of the screen's width and height that belongs to the edge (the gun's position stops at the edge, it never leaves the screen)
    bool recoil=true;                 // false: the slide never moves, for quiet play
    bool operator==(const GunOptions&) const=default;
};
constexpr uint32_t kGunEdgeMin=1,kGunEdgeMax=20;
bool gun_off_screen(float x,float y,const GunOptions&);       // x/y as GunReport's

// One gun's controls over time: turns reports into what the game gets.
struct GunOutput {
    enum class Kind:uint8_t { button,aim,lift,stick,reload } kind=Kind::button;   // lift: the next position is a new start, not a swing; reload: one press of the reload action
    GunButton button=GunButton::trigger; bool down=false;
    float x=0,y=0;
    bool operator==(const GunOutput&) const=default;
};
struct GunPlay { bool gameplay=false; GunOffscreen offscreen=GunOffscreen::off; GunReload reload=GunReload::magazine;
    uint32_t fire=1u<<unsigned(GunButton::trigger),weapon=1u<<unsigned(GunButton::stick);
    bool both=false; };   // gameplay: the magazine and the off-screen reload exist only while the game is played
GunPlay gun_play(const GunOptions&,unsigned player,bool gameplay);   // with the trigger to shoot and the stick to change the weapon; a game with a table of its own changes the last three. fire, weapon: the buttons (a bit per GunButton) that shoot and that change the weapon. both: front and rear
// together do something of their own, so the rear button waits kGunBothWait for the front one
constexpr uint64_t kGunBothWait=100000000ull;
class GunState {
public:
    void feed(const GunReport&,uint64_t now_ns,const GunPlay&,const GunOptions&,std::vector<GunOutput>& out);
    void tick(uint64_t now_ns,const GunPlay&,const GunOptions&,std::vector<GunOutput>& out);   // once per loop, reports or not: a gun that is held still sends none
    void reset(std::vector<GunOutput>& out);        // the gun went away or the game stopped listening: everything held is let go, the magazine is in
    bool magazine_out() const { return magazine_out_; }   // the gun cannot fire
private:
    void reload(std::vector<GunOutput>& out);
    void send(GunButton,bool down,std::vector<GunOutput>& out);
    uint32_t raw_=0,sent_=0;           // the buttons as the gun has them, and as the game was told
    std::array<int8_t,2> stick_{};
    bool magazine_out_=false;
    bool held_=false,waiting_=false;   // held_: the sight stands still; waiting_: a position arrived meanwhile
    bool off_=false;                   // the gun points off the screen
    float x_=.5f,y_=.5f;
    void sides(uint32_t pressed,uint32_t released,uint64_t now,bool both,std::vector<GunOutput>& out);   // the front and the rear button
    uint64_t hold_until_=0,strike_at_=0,rear_at_=0;   // rear_at_: the rear button is down since then and the game does not know yet
};
}
