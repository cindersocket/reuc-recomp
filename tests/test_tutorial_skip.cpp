#include "check.h"
#include "tutorial_skip.h"
#include <random>
// Random presses on random tutorial pages against the rules as the player knows them.
int main() {
    std::mt19937 random(20261225);
    const auto one_in=[&](unsigned n) { return random()%n==0; };
    unsigned skipped=0,pages=0;
    for(int round=0;round<4000;++round) {
        uc::TutorialSkip skip; uc::TutorialSkip::Input in,old; uint64_t now=1+random()%1000000; bool open=false,asked=false; uint64_t held=0; bool fresh_key=false,fresh_hold=false,was_press=false;
        for(int step=0;step<400;++step) {
            now+=1000000ull*(1+random()%60); old=in;
            if(one_in(40))in.key=!in.key; if(one_in(30))in.hold=!in.hold; if(one_in(12))in.press=!in.press; if(one_in(25))in.on_target=!in.on_target;
            const bool was=open; if(one_in(60))open=!open;
            if(open && !was) { asked=false; held=0; fresh_key=!in.key; fresh_hold=!in.hold; was_press=in.press; ++pages; }
            fresh_key|=!in.key; fresh_hold|=!in.hold;                       // a button that was down as the page opened has to be let go first
            const bool hold=in.hold && fresh_hold; if(!hold)held=0; else if(!held)held=now;
            const bool shot=in.press && !was_press && in.on_target; was_press=in.press;
            const bool wanted=open && !asked && ((in.key && fresh_key) || shot || (held && now-held>=uc::TutorialSkip::kHoldTime));
            CHECK(skip.update(open,in,now)==wanted);
            asked|=wanted; skipped+=wanted;
            CHECK(skip.offered()==(open && !asked));
            CHECK(skip.progress()>=0 && skip.progress()<=1 && (open || skip.progress()==0));
        }
    }
    CHECK(pages>1000 && skipped>500);
    return 0;
}
