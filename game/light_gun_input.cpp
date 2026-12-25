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
bool gun_targets_fit(const GunScreen& s) {
    for(const auto& t:kGunTargets) {
        const float x=s.display_x+t[0]*s.display_w-s.window_x,y=s.display_y+t[1]*s.display_h-s.window_y;
        if(x<s.window_w*.03f || x>s.window_w*.97f || y<s.window_h*.03f || y>s.window_h*.97f) return false;
    }
    return true;
}
LightGunInput::LightGunInput(Opener opener) : opener_(std::move(opener)) {
    reader_=std::thread([this] { read(); });
    for(unsigned n=0;n<kGunPlayers;++n) senders_[n]=std::thread([this,n] { send(n); });
}
LightGunInput::~LightGunInput() {
    cancel_calibration();
    while(calibrating()) std::this_thread::sleep_for(std::chrono::milliseconds(10));   // a gun that is saving gets its three seconds
    { std::lock_guard lock(mutex_); if(settings_known_) order(now_ns());   // what the end of a calibration still has to tell its gun
      for(auto& command:rack_.closing()) if(command.player<kGunPlayers) commands_[command.player].push_back(std::move(command)); stop_=true; }
    wake_.notify_all();
    for(auto& sender:senders_) sender.join();   // each sends what is left while the reader still keeps the devices
    { std::lock_guard lock(mutex_); senders_done_=true; }
    reader_.join();
}
void LightGunInput::read() {
    std::unique_ptr<GunTransport> transport;
    try { transport=opener_(); } catch(const std::exception& error) { std::fprintf(stderr,"[lightgun] guns unavailable: %s\n",error.what()); }
    { std::lock_guard lock(mutex_); transport_=transport.get(); supported_=transport!=nullptr; }
    if(!transport) return;
    std::vector<GunEvent> events;
    for(;;) {
        events.clear();
        transport->poll(events,20);
        std::unique_lock lock(mutex_);
        const uint64_t now=now_ns();
        if(senders_done_) break;
        for(const auto& event:events) switch(event.kind) {
            case GunEvent::Kind::arrived: rack_.arrive(event.id,event.vendor,event.product,event.readable,now); break;
            case GunEvent::Kind::left: if(const auto n=rack_.number(event.id)) pressed_[*n]=0; rack_.leave(event.id); break;
            case GunEvent::Kind::report:
                if(const auto report=parse_gun_report(event.report)) {
                    calibration_report(event.id,*report,now);
                    if(const auto player=rack_.report(event.id,*report,now)) {
                        if(reports_.size()>=8192) reports_.clear();   // the main loop has stood still for seconds
                        reports_.push_back({*player,*report,now});
                    }
                }
                break;
        }
        if(stop_ || !settings_known_) continue;
        order(now);
    }
}
void LightGunInput::order(uint64_t now) {
    bool any=false;
    const auto queue=[&](GunCommand command) { any=true; command.at=now; commands_[command.player].push_back(std::move(command)); };
    for(const auto& o:calibration_.tick(now,usable())) if(auto command=rack_.carry_out(o,orders_.recoil)) queue(std::move(*command));
    for(auto& command:rack_.tick(now,calibration_.active() ? gun_calibration_orders(orders_) : orders_)) queue(std::move(command));
    if(any) wake_.notify_all();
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
        const bool serial=command.reads.empty(),kick=serial && command.text>="Z0" && command.text<="Z5";   // Z0, the slide's lock, too: late it would only take from its time
        if(kick && now_ns()-command.at>300000000) { lock.lock(); continue; }   // a kick that comes late is worse than none
        const unsigned tries=!serial || kick ? 1 : 75;   // the serial port appears some time after the gun, five seconds were seen; what is lost here the gun would never be told
        for(unsigned attempt=0;attempt<tries && !sent;++attempt) {   // the serial port appears a moment after the gun, and another program may have it open
            sent=command.reads.empty() ? transport->command(command.id,command.text) : transport->calibrate(command.id,command.reads);
            {
                std::lock_guard again(mutex_);
                if(serial) rack_.carried(command.id,sent,now_ns());
                if(sent || attempt+1==tries || !rack_.number(command.id)) break;   // the gun is gone
                if(stop_ && !rack_.just_came(command.id,now_ns())) break;          // the game ends: only a port that may still appear is worth waiting for
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        if(sent && serial) std::this_thread::sleep_for(std::chrono::nanoseconds(kGunPause));
        std::fprintf(stderr,"[lightgun] gun %u: %s %s %s\n",player+1,command.reads.empty() ? "command" : "calibration",command.text.c_str(),sent ? "sent" : "not sent");
        lock.lock();
        if(serial && !kick && !sent) {   // what else waits for it would fail the same way
            std::erase_if(commands,[&](const GunCommand& c) { return c.id==command.id && c.reads.empty() && !c.turn; });
            rack_.refused(command.id,now_ns());
        }
        if(command.turn) calibration_.finished(*command.turn,sent,now_ns());
    }
}
std::array<bool,kGunPlayers> LightGunInput::usable() const {
    const auto status=rack_.status(); std::array<bool,kGunPlayers> out{};
    for(unsigned n=0;n<kGunPlayers;++n) out[n]=status.players[n].plays();
    return out;
}
void LightGunInput::calibration_report(uint64_t id,const GunReport& r,uint64_t now) {
    const auto n=rack_.number(id);
    if(!n) return;
    const uint32_t pressed=r.buttons&~pressed_[*n];
    pressed_[*n]=r.buttons;
    if(r.aimed) { pointed_[*n]=r; pointed_at_[*n]=now; } else if(r.off) pointed_at_[*n]=0;
    if((pressed&1) && (calibration_.has_mouse(*n) || rack_.at_rest(*n))) calibration_.trigger(*n,now);
    if(r.mode==GunMode::controller && (pressed&(1u<<unsigned(GunButton::front)))) calibration_.front(*n,now);
}
void LightGunInput::calibrate(bool room) {
    std::lock_guard lock(mutex_);
    if(calibration_.active()) return;
    pointed_at_.fill(0);
    if(room) calibration_.start(usable(),now_ns()); else calibration_.no_room(now_ns());
}
void LightGunInput::cancel_calibration() { std::lock_guard lock(mutex_); calibration_.cancel(now_ns()); }
LightGunInput::Calibration LightGunInput::calibration() const {
    std::lock_guard lock(mutex_);
    Calibration out; out.view=calibration_.view(); const uint64_t now=now_ns();
    for(unsigned n=0;n<kGunPlayers;++n) { out.aim[n]={pointed_[n].x,pointed_[n].y}; out.aimed[n]=pointed_at_[n] && now-pointed_at_[n]<1500000000; }   // a gun that sees no screen stops reporting
    out.offered=offered_ && !calibration_.active();
    for(const auto& hold:hold_) out.hold=std::max(out.hold,hold.progress(now));
    return out;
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
    std::deque<Timed> reports; GunStatus status; bool calibrating=false;
    {
        std::lock_guard lock(mutex_);
        reports.swap(reports_); orders_.offscreen=settings.offscreen; orders_.recoil=settings.recoil; settings_known_=true; status=rack_.status();
        if(!stop_) order(now_ns());   // here too, not only in the reader: the slide should kick with the shot
        calibrating=calibration_.active();
    }
    const uint64_t now=now_ns();
    active=active && !calibrating;
    offered_=offer_ && active && (status.players[0].plays() || status.players[1].plays());
    if(!offered_) for(auto& hold:hold_) hold.reset();
    for(auto& item:reports) {   // the front button on the title screen is the calibration's; once taken it stays so until it is let go
        const uint32_t front=1u<<unsigned(GunButton::front); const unsigned n=item.player;
        if(offered_) hold_[n].feed(item.report,item.ns);
        front_taken_[n]=(item.report.buttons&front) && (offered_ || front_taken_[n]);
        if(front_taken_[n] && players[n].input) item.report.buttons&=~front;
    }
    for(unsigned n=0;offered_ && n<kGunPlayers;++n) {
        if(status.players[n].present && hold_[n].progress(now)<1) continue;
        hold_done_|=status.players[n].present; hold_[n].reset();
    }
    out_.clear();
    const auto quiet=[&](unsigned n,NativeInput* input) {   // lets go of what the gun holds in `input`
        state_[n].reset(out_); deliver(n,{input},screen,now);
        if(input) { input->gun_reset(); }
    };
    for(unsigned n=0;n<kGunPlayers;++n) {
        const uint64_t id=status.players[n].present ? status.players[n].id : 0;
        const bool gone=present_[n] && present_[n]!=id;   // also when another gun has taken its place
        present_[n]=id;
        if(fed_[n] && (gone || !active || fed_[n]!=players[n].input)) { quiet(n,fed_[n]); fed_[n]=nullptr; }
    }
    for(const auto& item:reports) {
        const uint32_t before=std::exchange(captured_[item.player],item.report.buttons);
        for(unsigned b=0;!active && !calibrating && capture_ && b<unsigned(GunButton::count);++b)
            if((item.report.buttons&~before)&(1u<<b)) capture_({PhysicalKind::gun_button,uint16_t(b)},true);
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
