#pragma once
#include "gun_settings.h"
#include "light_guns.h"
#include <memory>
#include <vector>
namespace uc {
class NativeInput;
// The light guns (lightgun/light_guns.h) for this game's players: what a gun does goes to a player's NativeInput.
class LightGunInput : public LightGuns {
public:
    explicit LightGunInput(Opener opener=open_gun_transport);
    ~LightGunInput();
    struct Player { NativeInput* input=nullptr; bool gameplay=false; };   // null: this gun plays for nobody (yet)
    void update(std::array<Player,kGunPlayers> players,bool active,const GunScreen&,const GunSettings&,const std::function<Player()>& joining={});
    void capture_sink(std::function<void(PhysicalInput,bool)> sink);
private:
    struct Sink;
    LightGuns::Player player(const Player&,unsigned number,const GunSettings&);
    std::vector<std::unique_ptr<Sink>> sinks_;   // one for each NativeInput that has had a gun
};
}
