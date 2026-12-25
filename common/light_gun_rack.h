#pragma once
#include "gun_calibration.h"
#include "light_gun.h"
#include <string>
namespace uc {
// Which guns are plugged in, whose they are, and which commands they still need. No I/O and no clock of its own: the reader (game/light_gun_input.h) tells it what happened and sends
// what tick() asks for. The commands are the maker's two-letter ones: ZJ controller mode, ZM mouse mode, ZA / ZB the gun's own off-screen reload on / off, ZS / ZX the computer / the gun
// itself drives slide, rumble and lights; under ZS: Z1..Z5 one kick of the slide and that many lights, Z0 the slide locked back, Z6 the slide released with all five lights.
enum class GunProblem:uint8_t { none,switch_failed,no_access,no_commands };   // switch_failed: it stays a mouse; no_access: the system does not let the game read it; no_commands: its serial port cannot be used
struct GunLink {
    bool present=false; GunMode mode=GunMode::unknown; GunProblem problem=GunProblem::none; uint64_t id=0;
    bool plays() const { return present && (problem==GunProblem::none || (problem==GunProblem::no_commands && mode==GunMode::controller)); }   // also while it is still being switched; a gun with a problem is at best a mouse, and then the mouse has to work
    bool operator==(const GunLink&) const=default;
};
struct GunStatus {
    std::array<GunLink,kGunPlayers> players{};
    bool bad_number=false;    // a gun set to player 3 or 4
    bool same_number=false;   // two guns set to the same player: the second is not used
    bool operator==(const GunStatus&) const=default;
};
// reads: calibration bytes go this way, not over the serial port (common/gun_calibration.h); text then only names them. at: when it was given. turn: the calibration waits for the answer to this one.
struct GunCommand { uint64_t id=0; std::string text; unsigned player=0; std::vector<GunRead> reads{}; std::optional<unsigned> turn{}; uint64_t at=0; bool operator==(const GunCommand&) const=default; };
// The weapon in a player's hands. known: the game has said so; reloading: the shots are on their way, the gun keeps showing what it shows.
struct GunAmmo { bool known=false,reloading=false; uint32_t weapon=0,left=0,capacity=0; bool operator==(const GunAmmo&) const=default; };
struct GunOrders {
    std::array<GunOffscreen,kGunPlayers> offscreen{};
    bool drive=false;                             // the game drives slide and lights; false: the gun kicks at its trigger by itself
    std::array<GunAmmo,kGunPlayers> ammo{};
    bool recoil=true;                             // false: the game takes the slide over whatever `drive` says and never moves it; the lights stand still too, every command for them kicks
};
GunOrders gun_calibration_orders(GunOrders);      // meanwhile: the game has the slides, let go, and kicks them for the calibration's shots only
// Safety: the magnet that holds the slide back gets hot. In any 30 seconds a gun's slide is locked for 10 seconds at most, however often the weapon runs empty and whether or not the
// gun is plugged in again. The game stops half a second earlier, because a command needs a moment to arrive; a lock that could not last a second is not begun.
constexpr uint64_t kGunLockSpan=30000000000ull,kGunLockMost=10000000000ull,kGunLockLimit=kGunLockMost-500000000ull,kGunLockLeast=1000000000ull;
constexpr uint64_t kGunPause=100000000ull;        // between two commands to the same gun (the maker: 83 ms at least)
constexpr uint64_t kGunListen=250000000ull;       // how long a new gun is listened to before it is switched: only a mouse report now tells that it was a mouse
constexpr uint64_t kGunSettle=300000000ull;       // reports of the old mode may still arrive this long after the command
constexpr uint64_t kGunRetry=2000000000ull;
constexpr unsigned kGunTries=3;
constexpr uint64_t kGunPortLate=8000000000ull;    // a gun's serial port may appear this long after the gun (five seconds were seen)
class GunRack {
public:
    void arrive(uint64_t id,uint16_t vendor,uint16_t product,bool readable,uint64_t now_ns);   // readable=false: found, but the system refuses it
    void leave(uint64_t id);
    // The player the report belongs to when the game is to have it; nullopt for a gun that plays for nobody, or that is still a mouse (the system has it then).
    std::optional<unsigned> report(uint64_t id,const GunReport&,uint64_t now_ns);
    std::vector<GunCommand> tick(uint64_t now_ns,const GunOrders&);   // at most one command per gun and call
    // How the commands fare. carried: one attempt; until the first succeeds the gun is not judged by what it does. refused: given up, the gun knows nothing of it; everything is told anew later.
    void carried(uint64_t id,bool ok,uint64_t now_ns);
    void refused(uint64_t id,uint64_t now_ns);
    bool just_came(uint64_t id,uint64_t now_ns) const;   // its port may still appear
    std::vector<GunCommand> closing() const;      // the game ends: the slide is let go, the gun drives itself again, and one that was seen as a mouse before the first command becomes one again
    GunStatus status() const;
    // Calibration: which player this gun is (nullopt for one the game does not use).
    std::optional<unsigned> number(uint64_t id) const;
    bool at_rest(unsigned player) const;          // the game has its slide, let go, and the gun has been told everything else: it may be taken
    // What the calibration asks for, as a command (none for `back`). From `mouse` to `back` it has the gun: tick() sends that gun nothing and what it reports changes nothing; then
    // controller mode and all its settings are sent again.
    std::optional<GunCommand> carry_out(const GunCalibrationOrder&,bool recoil=true);   // recoil=false: no kicks
private:
    struct Gun {
        uint64_t id=0; unsigned number=0; bool readable=true;
        uint64_t arrived=0,sent=0; unsigned tries=0;
        GunMode mode=GunMode::unknown; bool was_mouse=false,failed=false,mouse_again=false;
        std::optional<bool> own_reload;           // what ZA / ZB last told it
        uint64_t next=0;                          // no command before this
        bool cleared=false;                       // ZX was sent once: a game that crashed may have left the gun under its control, without recoil
        bool driven=false,locked=false;           // ZS was sent; Z0 was the last word about the slide
        std::optional<GunAmmo> shown;             // what the lights say
        bool taken=false,returned=false;          // for the calibration; given back and not a controller again yet
        bool blocked=false,no_commands=false;     // no command got through so far; and it was given up
        bool known=false;                         // was_mouse is from before the calibration, after which a gun starts anew
    };
    struct Lock { uint64_t from=0,to=0; };        // to=0: still locked
    uint64_t locked_time(unsigned player,uint64_t now_ns);   // within the last kGunLockSpan
    void unlock(Gun&,uint64_t now_ns);
    std::string show(Gun&,const GunAmmo&,uint64_t now_ns);   // the command that brings the gun to this ammo, empty for none
    Gun* player(unsigned number);
    const Gun* player(unsigned number) const;
    std::array<std::optional<bool>,kGunPlayers> before_;   // was_mouse of a gun that left while it was taken
    std::vector<Gun> guns_;                       // in the order they came
    std::array<std::vector<Lock>,kGunPlayers> locks_;   // by player, not by plugged-in gun: a gun that comes back is still warm
};
}
