#include "light_gun_input.h"
#include "native_input.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
namespace uc {
namespace { uint64_t now_ns() { return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); } }
std::array<float,2> gun_window_pixel(const GunScreen& s,float x,float y) {
    const float px=(s.display_x+x*s.display_w-s.window_x)/std::max(1.f,s.window_w),py=(s.display_y+y*s.display_h-s.window_y)/std::max(1.f,s.window_h);
    return {std::clamp(px,0.f,1.f)*s.pixels_w,std::clamp(py,0.f,1.f)*s.pixels_h};
}
LightGunInput::LightGunInput(Opener opener) : opener_(std::move(opener)) {
    reader_=std::thread([this] { read(); });
    for(unsigned n=0;n<kGunPlayers;++n) senders_[n]=std::thread([this,n] { send(n); });
}
LightGunInput::~LightGunInput() {
    { std::lock_guard lock(mutex_); for(auto& command:rack_.closing()) if(command.player<kGunPlayers) commands_[command.player].push_back(std::move(command)); stop_=true; }
    wake_.notify_all();
    for(auto& sender:senders_) sender.join();   // each sends what is left while the reader still keeps the devices
    { std::lock_guard lock(mutex_); transport_=nullptr; }
    wake_.notify_all();
    reader_.join();
}
void LightGunInput::read() {
    std::unique_ptr<GunTransport> transport;
    try { transport=opener_(); } catch(const std::exception& error) { std::fprintf(stderr,"[lightgun] guns unavailable: %s\n",error.what()); }
    { std::lock_guard lock(mutex_); transport_=transport.get(); }
    if(!transport) return;
    std::vector<GunEvent> events;
    for(;;) {
        events.clear();
        transport->poll(events,20);
        const uint64_t now=now_ns();
        std::unique_lock lock(mutex_);
        if(stop_ && !transport_) break;              // the sender is done with it
        for(const auto& event:events) switch(event.kind) {
            case GunEvent::Kind::arrived: rack_.arrive(event.id,event.vendor,event.product,event.readable,now); break;
            case GunEvent::Kind::left: rack_.leave(event.id); break;
            case GunEvent::Kind::report:
                if(const auto report=parse_gun_report(event.report)) if(const auto player=rack_.report(event.id,*report,now)) {
                    if(reports_.size()>=8192) reports_.clear();   // the main loop has stood still for seconds
                    reports_.push_back({*player,*report,now});
                }
                break;
        }
        if(stop_ || !settings_known_) continue;
        order(now);
    }
}
void LightGunInput::order(uint64_t now) {
    auto commands=rack_.tick(now,orders_);
    if(commands.empty()) return;
    for(auto& command:commands) commands_[command.player].push_back(std::move(command));
    wake_.notify_all();
}
void LightGunInput::ammo(bool drive,const std::array<GunAmmo,kGunPlayers>& ammo) { std::lock_guard lock(mutex_); orders_.drive=drive; orders_.ammo=ammo; }
void LightGunInput::send(unsigned player) {
    auto& commands=commands_[player];
    std::unique_lock lock(mutex_);
    for(;;) {
        wake_.wait(lock,[&] { return stop_ || !commands.empty(); });
        if(commands.empty()) return;
        const auto command=commands.front(); commands.pop_front();
        auto* transport=transport_;
        if(!transport) continue;
        lock.unlock();
        bool sent=false;
        const unsigned tries=command.text>="Z1" && command.text<="Z5" ? 1 : 5;   // a kick that comes late is worse than none
        for(unsigned attempt=0;attempt<tries && !sent;++attempt) {   // the serial port appears a moment after the gun, and another program may have it open
            sent=transport->command(command.id,command.text);
            if(!sent && stop_) break;
            if(!sent) std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        std::fprintf(stderr,"[lightgun] gun %u: command %s %s\n",player+1,command.text.c_str(),sent ? "sent" : "not sent");
        lock.lock();
    }
}
GunStatus LightGunInput::status() const { std::lock_guard lock(mutex_); return rack_.status(); }
void LightGunInput::inject(unsigned player,const GunReport& report,uint64_t ns) {
    if(player>=kGunPlayers) return;
    std::lock_guard lock(mutex_); reports_.push_back({player,report,ns});
}
void LightGunInput::deliver(unsigned n,const Player& player,const GunScreen& screen,uint64_t now) {
    NativeInput* input=player.input;
    if(input) for(const auto& o:out_) switch(o.kind) {
        case GunOutput::Kind::button:
            input->gun_fire_lock(state_[n].magazine_out());
            if(o.button==GunButton::stick && o.down) state_[n].magazine_in();   // the next weapon has a magazine of its own
            input->host_button({PhysicalKind::gun_button,uint16_t(o.button)},o.down);
            if(o.down) ++activity_[n];
            break;
        case GunOutput::Kind::aim: {
            const auto at=gun_window_pixel(screen,o.x,o.y);
            input->host_gun_aim(at[0],at[1],screen.pixels_w,screen.pixels_h,now,screen.window_w/std::max(1u,screen.pixels_w)); break;
        }
        case GunOutput::Kind::lift: input->aim_lift(); break;
        case GunOutput::Kind::stick: input->host_gun_stick(o.x,o.y); break;
        case GunOutput::Kind::reload:
            input->gun_fire_lock(false);
            input->host_button({PhysicalKind::gun_button,kGunReload},true); input->host_button({PhysicalKind::gun_button,kGunReload},false); break;
    }
    if(input) input->gun_fire_lock(state_[n].magazine_out());
    out_.clear();
}
void LightGunInput::update(std::array<Player,kGunPlayers> players,bool active,const GunScreen& screen,const GunSettings& settings,const std::function<Player()>& joining) {
    std::deque<Timed> reports; GunStatus status;
    {
        std::lock_guard lock(mutex_);
        reports.swap(reports_); orders_.offscreen=settings.offscreen; orders_.recoil=settings.recoil; settings_known_=true; status=rack_.status();
        if(!stop_) order(now_ns());   // here too, not only in the reader: the slide should kick with the shot
    }
    const uint64_t now=now_ns();
    out_.clear();
    const auto quiet=[&](unsigned n,NativeInput* input) {   // lets go of what the gun holds in `input`
        state_[n].reset(out_); deliver(n,{input},screen,now);
        if(input) { input->gun_reset(); }
    };
    for(unsigned n=0;n<kGunPlayers;++n) {
        const bool gone=present_[n] && !status.players[n].present;
        present_[n]=status.players[n].present;
        if(fed_[n] && (gone || !active || fed_[n]!=players[n].input)) { quiet(n,fed_[n]); fed_[n]=nullptr; }
    }
    if(!active) return;   // what arrived meanwhile never turns into a press
    for(const auto& item:reports) {
        const unsigned n=item.player;
        if(!players[n].input) {
            if(n==1 && joining && (item.report.buttons&(1u<<unsigned(GunButton::front)))) players[n]=joining();
            if(!players[n].input) continue;
            state_[n].feed(item.report,item.ns,gun_play(settings,n,players[n].gameplay),settings,out_); out_.clear();   // the press that joined does nothing else
            fed_[n]=players[n].input; continue;
        }
        if(!fed_[n]) {   // starts to play: a button held since before is no press
            GunReport held=item.report; state_[n]=GunState{};
            state_[n].feed(held,item.ns,{false,GunOffscreen::off},settings,out_);
            std::erase_if(out_,[](const GunOutput& o) { return o.kind==GunOutput::Kind::button || o.kind==GunOutput::Kind::reload; });
            fed_[n]=players[n].input;
            if(item.report.buttons) ++activity_[n];
            deliver(n,players[n],screen,item.ns); continue;
        }
        state_[n].feed(item.report,item.ns,gun_play(settings,n,players[n].gameplay),settings,out_);
        deliver(n,players[n],screen,item.ns);
    }
    for(unsigned n=0;n<kGunPlayers;++n) if(fed_[n]) { state_[n].tick(now,gun_play(settings,n,players[n].gameplay),settings,out_); deliver(n,players[n],screen,now); }
}
}
