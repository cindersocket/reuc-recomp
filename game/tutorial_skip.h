#pragma once
#include <algorithm>
#include <cstdint>
namespace uc {
// "Skip all tutorials", offered while a tutorial page is open: a key at once, a click or a shot at the offer itself, or a button that is held. No I/O: the caller says what is down.
class TutorialSkip {
public:
    static constexpr uint64_t kHoldTime=1000000000ull;
    struct Input { bool key=false,hold=false,press=false,on_target=false; };   // press: the button that turns the page, on_target: the pointer is on the offer
    // Once per loop. True once, when the player asks for it. What was down already as the page opened counts only after it was let go.
    bool update(bool offer,const Input& in,uint64_t now) {
        if(!offer) { *this={}; return false; }
        if(!offered_) { offered_=true; old_=in; }
        old_.key&=in.key; old_.hold&=in.hold;
        const bool hold=in.hold && !old_.hold;
        if(!hold)since_=0; else if(!since_)since_=now;
        progress_=since_ ? std::min(1.f,float(double(now-since_)/double(kHoldTime))) : 0.f;
        const bool shot=in.press && !old_.press && in.on_target; old_.press=in.press;
        over_=in.on_target;
        if(done_ || !((in.key && !old_.key) || shot || progress_>=1))return false;
        done_=true; return true;
    }
    bool offered() const { return offered_ && !done_; }
    bool over() const { return over_; }
    float progress() const { return progress_; }
private:
    Input old_;
    uint64_t since_=0;
    float progress_=0;
    bool offered_=false,done_=false,over_=false;
};
}
