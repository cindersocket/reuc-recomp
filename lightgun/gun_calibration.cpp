#include "gun_calibration.h"
#include <utility>
namespace lightgun {
std::vector<GunRead> gun_calibration_reads(uint8_t byte) {
    std::vector<GunRead> reads;
    for(int bit=7;bit>=0;--bit) {
        if(byte>>bit&1) reads.push_back(GunRead::set);
        if(bit) reads.push_back(GunRead::shift);
    }
    return reads;
}
std::vector<GunRead> gun_register_clear() { return std::vector<GunRead>(8,GunRead::shift); }
using Stage=GunCalibrationStage; using Result=GunCalibrationResult; using Kind=GunCalibrationOrder::Kind;
void GunCalibration::order(Kind kind,uint8_t byte) {
    const GunCalibrationOrder o{kind,view_.player,byte,turn_};
    if(o.answered()) ++unanswered_;
    out_.push_back(o);
}
void GunCalibration::start(std::array<bool,kGunPlayers> present,uint64_t now) {
    if(active() || std::none_of(present.begin(),present.end(),[](bool p) { return p; })) return;
    const unsigned turn=turn_; *this=GunCalibration{}; turn_=turn; waiting_=present; next(now);
}
void GunCalibration::no_room(uint64_t now) { if(active()) return; const unsigned turn=turn_; *this=GunCalibration{}; turn_=turn; view_.stage=Stage::no_room; since_=now; }
void GunCalibration::next(uint64_t now) {
    ++turn_; since_=now; accept_=now+kGunFirstShot; view_.target=view_.seconds=0; begun_=save_sent_=away_=false; unanswered_=0;
    if(!stopping_) for(unsigned n=0;n<kGunPlayers;++n) if(waiting_[n]) { waiting_[n]=false; view_.player=n; view_.stage=Stage::ready; return; }
    const bool told=std::any_of(view_.results.begin(),view_.results.end(),[](Result r) { return r!=Result::none && r!=Result::skipped; });
    view_.stage=stopping_ || !told ? Stage::idle : Stage::check;
}
// This gun's turn is over. What is still on its way to it is carried out first; then the cancel, then it is the game's again.
void GunCalibration::end(Result result,uint64_t now) {
    if(begun_ && result!=Result::unplugged) { order(Kind::clear); order(Kind::byte,kGunCancelByte); order(Kind::clear); }   // clear first: half a byte must not spoil the cancel
    if(taken_) order(Kind::back);
    taken_=false; view_.results[view_.player]=result; next(now);
}
void GunCalibration::trigger(unsigned player,uint64_t now) {
    if(view_.stage==Stage::check && player<kGunPlayers) { out_.push_back({Kind::kick,player,0,turn_}); return; }
    if(player!=view_.player || now<accept_ || unanswered_) return;
    if(view_.stage==Stage::ready) { taken_=true; view_.stage=Stage::opening; order(Kind::mouse); order(Kind::clear); }
    else if(view_.stage==Stage::aim) { begun_=true; accept_=~uint64_t(0); order(Kind::kick); order(Kind::byte,kGunShotByte[view_.target]); }   // the kick with the pull; the gun measures at the end of the byte, a quarter of a second later, when the jolt is over
}
void GunCalibration::front(unsigned player,uint64_t now) {
    if(view_.stage==Stage::ready && player==view_.player) end(Result::skipped,now);
    else if(view_.stage==Stage::check || view_.stage==Stage::no_room) view_.stage=Stage::idle;
}
void GunCalibration::cancel(uint64_t now) {
    if(!active()) return;
    stopping_=true;
    if(view_.stage==Stage::check || view_.stage==Stage::no_room) view_.stage=Stage::idle;
    else if(view_.stage!=Stage::saving || !save_sent_) end(Result::skipped,now);
}
void GunCalibration::finished(unsigned turn,bool ok,uint64_t now) {
    if(!taken_ || turn!=turn_ || !unanswered_) return;   // of a turn that is over
    if(!ok) { end(Result::failed,now); return; }
    if(--unanswered_) return;
    switch(view_.stage) {
    case Stage::opening: view_.stage=Stage::aim; view_.target=0; accept_=now+kGunFirstShot; limit_=now+kGunCalibrationLimit; break;
    case Stage::aim:
        if(view_.target+1<kGunTargets.size()) { ++view_.target; accept_=now+kGunNextShot; } else { view_.stage=Stage::saving; since_=now; }
        break;
    case Stage::saving: begun_=false; since_=now; break;
    default: break;
    }
}
std::vector<GunCalibrationOrder> GunCalibration::tick(uint64_t now,std::array<bool,kGunPlayers> present) {
    now=std::max(now,since_);
    for(unsigned n=0;n<kGunPlayers;++n) if(waiting_[n] && !present[n]) { waiting_[n]=false; view_.results[n]=Result::unplugged; }
    switch(view_.stage) {
    case Stage::ready:
        if(!present[view_.player]) end(Result::unplugged,now);
        else if(now-since_>=kGunCalibrationWait) cancel(now);
        break;
    case Stage::opening: if(!present[view_.player]) end(Result::unplugged,now); break;
    case Stage::aim:
        if(!present[view_.player]) end(Result::unplugged,now);
        else if(now>=limit_ && !(view_.target+1==kGunTargets.size() && unanswered_)) end(Result::timed_out,now);
        break;
    case Stage::saving:
        if(!present[view_.player]) {
            if(!save_sent_ || now-since_>=kGunRestartTime) end(Result::unplugged,now);   // a lost save is told by finished()
            else away_=true;
        }
        else if(away_) end(Result::saved,now);
        else if(!save_sent_) { if(now-since_>=kGunSaveDelay) { save_sent_=true; order(Kind::byte,kGunSaveByte); } }
        else if(!unanswered_ && now-since_>=kGunSaveTime) end(Result::saved,now);
        break;
    case Stage::check: if(now-since_>=kGunCheckTime || std::none_of(present.begin(),present.end(),[](bool p) { return p; })) view_.stage=Stage::idle; break;
    case Stage::no_room: if(now-since_>=kGunCheckTime) view_.stage=Stage::idle; break;
    case Stage::idle: break;
    }
    view_.seconds=view_.stage==Stage::aim && limit_>now ? unsigned((limit_-now+999999999)/1000000000) : 0;
    return std::exchange(out_,{});
}
void GunHold::feed(const GunReport& r,uint64_t now) {
    if(r.mode!=GunMode::controller) return;
    const bool front=r.buttons&(1u<<unsigned(GunButton::front));
    if(front && !down_) from_=now;
    if(!front || r.stick[0] || r.stick[1]) from_=0;
    down_=front;
}
}
