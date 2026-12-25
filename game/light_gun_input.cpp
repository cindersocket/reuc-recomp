#include "light_gun_input.h"
#include "native_input.h"
#include <algorithm>
namespace uc {
struct LightGunInput::Sink final : GunSink {
    NativeInput& input; explicit Sink(NativeInput& i) : input(i) {}
    void magazine(bool out) override { input.gun_fire_lock(out); }
    void button(GunButton b,bool down) override { input.host_button({PhysicalKind::gun_button,uint16_t(b)},down); }
    void aim(const GunScreen& s,float x,float y,uint64_t now) override {
        const auto at=gun_window_pixel(s,x,y);
        input.host_gun_aim(at[0],at[1],s.pixels_w,s.pixels_h,now,s.window_w/std::max(1u,s.pixels_w));
    }
    void lift() override { input.aim_lift(); }
    void stick(float x,float y) override { input.host_gun_stick(x,y); }
    void reload() override { for(const bool down:{true,false}) input.host_button({PhysicalKind::gun_button,kGunReload},down); }
    void reset() override { input.gun_reset(); }
};
LightGunInput::LightGunInput(Opener opener) : LightGuns(std::move(opener)) {}
LightGunInput::~LightGunInput()=default;
LightGuns::Player LightGunInput::player(const Player& p,unsigned number,const GunSettings& settings) {
    if(!p.input) return {};
    auto it=std::find_if(sinks_.begin(),sinks_.end(),[&](const auto& sink) { return &sink->input==p.input; });
    if(it==sinks_.end()) it=sinks_.insert(sinks_.end(),std::make_unique<Sink>(*p.input));
    return {it->get(),gun_play(settings,number,p.gameplay)};
}
void LightGunInput::update(std::array<Player,kGunPlayers> players,bool active,const GunScreen& screen,const GunSettings& settings,const std::function<Player()>& joining) {
    std::function<LightGuns::Player()> join;
    if(joining) join=[&] { return player(joining(),1,settings); };
    LightGuns::update({player(players[0],0,settings),player(players[1],1,settings)},active,screen,settings,join);
}
void LightGunInput::capture_sink(std::function<void(PhysicalInput,bool)> sink) {
    if(!sink) { LightGuns::capture_sink({}); return; }
    LightGuns::capture_sink([sink=std::move(sink)](GunButton b) { sink({PhysicalKind::gun_button,uint16_t(b)},true); });
}
}
