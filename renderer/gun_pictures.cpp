#include "gun_pictures.h"
#include "gun_shapes.h"
#include <algorithm>
#include <cmath>
namespace uc {
namespace {
using namespace gun_draw;
constexpr unsigned kTrigger=1u<<0,kRelease=1u<<1,kFront=1u<<2,kStrike=1u<<3,kHat=1u<<4,kRear=1u<<5;
constexpr ImU32 kPlayer[2]={IM_COL32(232,72,64,255),IM_COL32(70,150,240,255)},kGold=IM_COL32(255,205,60,255);
// A 4 by 3 panel in the box, y down.
struct Panel {
    ImDrawList& list;Frame f;Look l;float t;
    Panel(ImDrawList& list,ImVec2 position,ImVec2 size,float phase,PromptStyle style):list(list),f(fit(position,size,kGunPictureAspect)),l(look(style)),t(phase-std::floor(phase)) {
        f.unit/=3;l.stroke*=.7f;   // large drawings need a lighter outline than the icons
        if(!std::isfinite(t))t=0;
    }
    bool visible() const {return f.unit>0;}
    // The gun with its middle at (x,y); returns its frame, to hang things on its parts.
    Frame pistol(float x,float y,float scale,unsigned lit,float angle=0,float magazine=0) {
        const Frame g=f.placed(x,y,scale,angle);gun(list,g,l,lit,magazine);return g;
    }
};
float part(float t,float from,float to) {const float x=std::clamp((t-from)/(to-from),0.f,1.f);return x*x*(3-2*x);}   // 0 before, 1 after, eased
bool between(float t,float from,float to) {return t>=from && t<to;}
float mix(float a,float b,float x) {return a+(b-a)*x;}
ImU32 faded(ImU32 color,float alpha) {return (color&0x00FFFFFFu)|(ImU32(std::clamp(alpha,0.f,1.f)*255)<<24);}
void ring(ImDrawList& list,const Frame& f,float x,float y,float r,ImU32 color,float width) {list.AddCircle(f.at(x,y),r*f.unit,color,32,width*f.unit);}
// A press: a ring that leaves the part and fades. at: the part, in the gun's units.
void ripple(Panel& p,const Frame& g,ImVec2 at,float x) {if(x>0 && x<1)ring(p.list,g,at.x,at.y,.14f+x*.22f,faded(p.l.lit,1-x),.045f);}
// Held down: a ring that closes and stays closed.
void held(Panel& p,const Frame& g,ImVec2 at,float x) {
    if(x<=0)return;
    for(int pass:{0,1}) {
        p.list.PathArcTo(g.at(at.x,at.y),.23f*g.unit,-kPi/2,-kPi/2+2*kPi*std::min(x,1.f),32);
        p.list.PathStroke(pass ? p.l.lit : p.l.seam,0,(pass ? .05f : .085f)*g.unit);
    }
}
constexpr ImVec2 kAtTrigger={.72f,.63f},kAtFront={.21f,.40f},kAtRear={.50f,.40f},kAtHat={1.25f,.17f},kMuzzle={-.17f,.21f};
// Everything drawn since `first` fades to k.
void fade(ImDrawList& list,int first,float k) {for(int v=first;v<list.VtxBuffer.Size;++v) {auto& c=list.VtxBuffer[v].col;c=faded(c,(c>>24)/255.f*k);}}
// A short, light line or three where something was hit.
void impact(ImDrawList& list,const Frame& f,const Look& l,std::initializer_list<ImVec2> directions,ImVec2 at,float x) {
    if(x<=0 || x>=1)return;
    const float from=.08f+x*.10f,to=from+.20f,alpha=std::min(1.f,2.2f*(1-x));
    for(int pass:{0,1})for(auto d:directions)   // the dark edge a little longer than the line
        stroke(list,f,{{at.x+d.x*(from-(pass ? 0 : .025f)),at.y+d.y*(from-(pass ? 0 : .025f))},{at.x+d.x*(to+(pass ? 0 : .025f)),at.y+d.y*(to+(pass ? 0 : .025f))}},faded(pass ? IM_COL32_WHITE : l.seam,alpha),pass ? .04f : .085f);
}
// The whole of it: a gun in a hand.
void held_gun(ImDrawList& list,const Frame& g,const Look& l,unsigned lit,Thumb thumb=Thumb::rest,float press=0,float magazine=0) {
    grip_hand_back(list,g,l);gun(list,g,l,lit,magazine);grip_hand_front(list,g,l,thumb,press);
}
// The magazine on its own, below the grip.
void loose_magazine(ImDrawList& list,const Frame& f,const Look& l,float down,float alpha) {
    if(alpha<=0)return;
    const int first=list.VtxBuffer.Size;const Frame g=f.shifted(down*.3f,down);
    shape(list,g,{{.93f,.62f},{1.14f,.60f},{1.24f,.88f},{1.00f,.90f}},l.idle,l.line,l.stroke);
    for(float y:{.67f,.76f})stroke(list,g,{{1.00f+(y-.67f)*.3f,y},{1.10f+(y-.67f)*.3f,y-.01f}},l.seam,.025f);
    shape(list,g,{{.91f,.87f},{1.32f,.84f},{1.36f,.95f},{1.33f,.98f},{.95f,1.f},{.91f,.96f}},l.idle,l.line,l.stroke);
    fade(list,first,alpha);
}
// The two halves of a reload, x 0..1 through each; the frame is that of the resting gun.
void release_step(ImDrawList& list,const Frame& f,const Look& l,float x) {
    const float press=part(x,.05f,.2f)-part(x,.55f,.72f),out=std::clamp((x-.2f)/.38f,0.f,1.f),back=part(x,.8f,.97f);
    const Frame g=f.shifted(0,press*.02f);
    grip_hand_back(list,g,l);
    if(back<=0)loose_magazine(list,g,l,out*out*.62f,1-part(x,.42f,.58f));
    const bool in=x<=.2f || back>0;
    if(back>0 && back<1)loose_magazine(list,g,l,0,back);
    gun(list,g,l,press>.3f || x<.2f ? kRelease : 0,in && (back<=0 || back>=1) ? 0 : -1);
    grip_hand_front(list,g,l,press>.05f ? Thumb::release : Thumb::rest);
}
void strike_step(ImDrawList& list,const Frame& f,const Look& l,float x,float hang) {
    constexpr float kRest=.35f;   // how far the hand waits below, of the way it draws back
    const float away=mix(kRest,1,part(x,0,.22f))*(1-std::clamp((x-.30f)/.09f,0.f,1.f));   // draws back, then up at once
    const float hit=x>=.39f ? 1.f : 0,since=(x-.39f)/.3f,kick=hit*std::max(0.f,1-since)*(since<.15f ? since/.15f : 1);
    const float leave=part(x,.72f,1);
    const Frame g=f.shifted(kick*.02f,-kick*.09f);
    const float out=hit>0 ? hang*part(x,.86f,1) : hang;   // out again for the next time round
    held_gun(list,g,l,kStrike,Thumb::rest,0,out);
    const float low=hit>0 ? leave*kRest : away;
    striking_hand(list,g,l,1.14f+out*.3f,1.03f+out+low*.18f);
    impact(list,g,l,{{-1,-.05f},{-.8f,-.6f}},{.84f,.93f},(x-.39f)/.3f);
    impact(list,g,l,{{1,.3f},{.75f,.75f}},{1.42f,1.02f},(x-.39f)/.3f);
}
// Everything drawn since `first`, narrowed about x by k (-1: seen in a mirror): the gun turning round, or the second player's gun.
void mirror(ImDrawList& list,int first,float x,float k) {
    for(int v=first;v<list.VtxBuffer.Size;++v)list.VtxBuffer[v].pos.x=x+(list.VtxBuffer[v].pos.x-x)*k;
}
void target(Panel& p,float x,float y,float r) {
    dot(p.list,p.f,x,y,r,IM_COL32_WHITE);dot(p.list,p.f,x,y,r*.68f,kPlayer[0]);dot(p.list,p.f,x,y,r*.36f,IM_COL32_WHITE);
}
void reticle(Panel& p,float x,float y,float r,ImU32 color) {
    ring(p.list,p.f,x,y,r,faded(p.l.seam,(color>>24)/255.f),.1f);ring(p.list,p.f,x,y,r,color,.055f);
    for(auto d:{ImVec2{1,0},ImVec2{-1,0},ImVec2{0,1},ImVec2{0,-1}})stroke(p.list,p.f,{{x+d.x*r*.55f,y+d.y*r*.55f},{x+d.x*r*1.4f,y+d.y*r*1.4f}},color,.055f);
}
void digit(Panel& p,float x,float y,unsigned player) {   // "1P", "2P" as the game writes its players, on the player's colour
    shape(p.list,p.f,{{x-.3f,y-.2f},{x+.3f,y-.2f},{x+.3f,y+.2f},{x-.3f,y+.2f}},kPlayer[player],p.l.line,.05f);
    if(player==0) {stroke(p.list,p.f,{{x-.18f,y-.06f},{x-.11f,y-.12f},{x-.11f,y+.12f}},IM_COL32_WHITE,.05f);}
    else stroke(p.list,p.f,{{x-.20f,y-.07f},{x-.15f,y-.12f},{x-.06f,y-.11f},{x-.03f,y-.05f},{x-.20f,y+.12f},{x-.02f,y+.12f}},IM_COL32_WHITE,.05f);
    stroke(p.list,p.f,{{x+.07f,y+.13f},{x+.07f,y-.12f},{x+.17f,y-.12f},{x+.21f,y-.06f},{x+.17f,y},{x+.07f,y}},IM_COL32_WHITE,.05f);
}
void slash(Panel& p,float cx,float cy,float r,float from,float to,float alpha) {   // the knife's cut: a tapering arc
    if(to-from<.3f || alpha<=0)return;   // a shorter cut is only a speck
    for(int i=0;i<16;++i) {
        const float a=mix(from,to,i/16.f),b=mix(from,to,(i+1)/16.f);
        stroke(p.list,p.f,{{cx+std::cos(a)*r,cy+std::sin(a)*r},{cx+std::cos(b)*r,cy+std::sin(b)*r}},faded(IM_COL32_WHITE,alpha*(i+1)/16.f),.03f+.09f*(i+1)/16.f);
    }
}
void burst(Panel& p,float x,float y,float scale) {
    const Frame g=p.f.shifted(x,y,scale);flash(p.list,g,0,0,p.l);
}
}
void draw_gun_aim_shoot(ImDrawList& list,ImVec2 position,ImVec2 size,float phase,PromptStyle style) {
    Panel p(list,position,size,phase,style);if(!p.visible())return;
    screen(list,p.f,.15f,.15f,2.05f,1.6f,p.l);
    target(p,.75f,.72f,.3f);
    const float aim=part(p.t,0,.45f)-part(p.t,.85f,1);
    reticle(p,mix(1.6f,.75f,aim),mix(1.15f,.72f,aim),.2f,p.l.lit);
    const bool shot=between(p.t,.52f,.72f);
    const Frame g=p.pistol(2.85f+(shot ? .08f : 0),2.07f,1.3f,between(p.t,.45f,.75f) ? kTrigger : 0,mix(-.04f,.2f,aim));
    if(shot) {flash(list,g,kMuzzle.x,kMuzzle.y,p.l);for(int i=0;i<5;++i) {const float a=i*kPi*.4f+.3f;stroke(list,p.f,{{.75f+std::cos(a)*.1f,.72f+std::sin(a)*.1f},{.75f+std::cos(a)*.42f,.72f+std::sin(a)*.42f}},kGold,.05f);}}
    ripple(p,g,kAtTrigger,part(p.t,.48f,.75f));
}
void draw_gun_reload_magazine(ImDrawList& list,ImVec2 position,ImVec2 size,float phase,PromptStyle style) {
    Panel p(list,position,size,phase,style);if(!p.visible())return;
    // the magazine falls, the hand brings the next one and strikes it home
    const Frame g=p.f.shifted(.97f,.20f,1.24f);const float t=p.t;
    if(t<.45f) {
        const float press=part(t,.06f,.15f)-part(t,.3f,.4f),out=std::clamp((t-.15f)/.2f,0.f,1.f);
        grip_hand_back(list,g,p.l);
        loose_magazine(list,g,p.l,out*out*.7f,1-part(t,.25f,.36f));
        gun(list,g,p.l,t<.34f ? kRelease : 0,-1);
        grip_hand_front(list,g,p.l,press>.1f ? Thumb::release : Thumb::rest);
        return;
    }
    const float come=part(t,.45f,.62f),up=std::clamp((t-.68f)/.05f,0.f,1.f),hang=.30f*(1-up),away=part(t,.88f,1);
    const float since=(t-.73f)/.12f,kick=since<0 || since>1 ? 0 : (since<.2f ? since*5 : (1-since)*1.25f);
    const Frame h=g.shifted(kick*.02f,-kick*.07f);
    grip_hand_back(list,h,p.l);
    const float below=(1-come)*.10f;
    if(hang+below>0)loose_magazine(list,h,p.l,hang+below,come);
    gun(list,h,p.l,t>=.73f ? kStrike : 0,t>=.73f ? 0 : -1);
    grip_hand_front(list,h,p.l,Thumb::rest);
    const int hand=list.VtxBuffer.Size;
    striking_hand(list,h,p.l,1.14f+(hang+below)*.3f,1.03f+hang+below+away*.3f);
    fade(list,hand,come*(1-away));
    impact(list,h,p.l,{{-1,-.05f},{-.8f,-.6f}},{.84f,.93f},(t-.73f)/.14f);
    impact(list,h,p.l,{{1,.3f},{.75f,.75f}},{1.42f,1.02f},(t-.73f)/.14f);
}
void draw_gun_reload_button(ImDrawList& list,ImVec2 position,ImVec2 size,float phase,PromptStyle style) {
    Panel p(list,position,size,phase,style);if(!p.visible())return;
    strike_step(list,p.f.shifted(.75f,.28f,1.35f),p.l,p.t,0);
}
// The gun swings from the screen to beside it; shot: fires there, else it only points there. x: 0..1 of the loop, f: 2.6 by 2.
void off_screen(ImDrawList& list,const Frame& f,const Look& l,float x,bool shot) {
    const float down=part(x,.08f,.32f)-part(x,.78f,.98f),fired=(x-.42f)/.3f,kick=shot && fired>0 && fired<1 ? (1-fired)*(1-fired) : 0;
    screen(list,f,.06f,.06f,1.26f,.82f,l);
    if(down<.6f) {   // where it aims while it is on the screen
        const ImU32 c=faded(l.lit,1-down/.6f);const float y=.44f+down*.5f;
        list.AddCircle(f.at(.62f,y),.12f*f.unit,c,24,.045f*f.unit);dot(list,f,.62f,y,.03f,c);
    }
    const float angle=shot ? mix(.42f,-.42f,down)+kick*.22f : mix(.42f,-.62f,down);
    const Frame g=f.placed(shot ? 1.40f : 1.40f,shot ? 1.17f : 1.12f,.86f,angle);
    const bool pull=shot && x>.36f && x<.62f;
    held_gun(list,g,l,pull ? kTrigger : 0,Thumb::rest,pull ? 1.f : 0);
    if(shot)impact(list,g,l,{{-1,0},{-.88f,-.45f},{-.88f,.45f}},{.0f,.21f},fired);
    else {   // it reloads by itself: a click at the magazine
        const float click=(x-.42f)/.3f;
        impact(list,g,l,{{-.3f,1},{.45f,.95f},{.08f,1.05f}},{1.14f,.92f},click);
    }
}
void draw_gun_reload_shoot_off(ImDrawList& list,ImVec2 position,ImVec2 size,float phase,PromptStyle style) {
    Panel p(list,position,size,phase,style);if(!p.visible())return;
    off_screen(list,p.f.shifted(.2f,.05f,1.36f),p.l,p.t,true);
}
void draw_gun_reload_aim_off(ImDrawList& list,ImVec2 position,ImVec2 size,float phase,PromptStyle style) {
    Panel p(list,position,size,phase,style);if(!p.visible())return;
    off_screen(list,p.f.shifted(.2f,.05f,1.36f),p.l,p.t,false);
}
void draw_gun_reload_hint(ImDrawList& list,ImVec2 position,ImVec2 size,GunReloadHint hint,float phase,PromptStyle style) {
    Frame f=fit(position,size,kGunHintAspect);if(f.unit<=0)return;
    Look l=look(style);l.stroke*=.85f;
    const float x=std::isfinite(phase) ? phase-std::floor(phase) : 0;
    switch(hint) {
    case GunReloadHint::release: release_step(list,f.shifted(.04f,.05f,.575f),l,x);break;
    case GunReloadHint::strike: strike_step(list,f.shifted(.16f,.045f,.445f),l,x,.14f);break;
    case GunReloadHint::shoot_off: off_screen(list,f.shifted(.05f,.01f,.445f),l,x,true);break;
    case GunReloadHint::aim_off: off_screen(list,f.shifted(.05f,.01f,.445f),l,x,false);break;
    }
}
void draw_gun_look(ImDrawList& list,ImVec2 position,ImVec2 size,float phase,PromptStyle style) {
    Panel p(list,position,size,phase,style);if(!p.visible())return;
    const int step=int(p.t*8)&7;const float within=p.t*8-int(p.t*8),push=part(within,0,.3f)-part(within,.75f,1);
    const float a=-kPi/2+step*kPi/4,ux=std::cos(a),uy=std::sin(a);
    screen(list,p.f,.15f,.15f,2.15f,1.65f,p.l);
    // what the player sees turns the other way
    const float x=1.15f-ux*push*.34f,y=.9f-uy*push*.26f;
    shape(list,p.f,{{x-.22f,y+.3f},{x-.22f,y-.12f},{x,y-.34f},{x+.22f,y-.12f},{x+.22f,y+.3f}},IM_COL32(140,170,205,255),p.l.seam,.035f);
    target(p,x,y,.1f);
    arrow(list,p.f,{1.15f+ux*.42f,.9f+uy*.34f},{1.15f+ux*.82f,.9f+uy*.64f},.13f,p.l);
    p.pistol(1.25f,2.3f,.95f,kHat);
    stroke(list,p.f,{{2.05f,1.95f},{2.6f,1.55f}},p.l.idle,.05f);   // the hat, enlarged
    hat(list,p.f.shifted(3.1f,1.15f,1.45f),0,0,p.l,1u<<step,false);
}
void draw_gun_next_weapon(ImDrawList& list,ImVec2 position,ImVec2 size,float phase,PromptStyle style) {
    Panel p(list,position,size,phase,style);if(!p.visible())return;
    const int weapon=int(p.t*3)%3;const float within=p.t*3-int(p.t*3);
    const bool down=within<.35f;
    const Frame g=p.pistol(1.2f,.95f,1.3f,kHat);
    ripple(p,g,kAtHat,part(within,0,.5f));
    const Frame h=p.f.shifted(3.04f,.95f,1.3f);
    hat(list,h,0,0,p.l,0,down);
    arrow(list,h,{.62f,-.45f},{.3f,-.16f},down ? .15f : .12f,p.l);
    for(int i=0;i<3;++i) {   // the weapons in hand: handgun, shotgun, launcher
        const float x=.3f+i*1.2f;const bool chosen=i==weapon;
        shape(list,p.f,{{x,1.95f},{x+1.f,1.95f},{x+1.f,2.75f},{x,2.75f}},chosen ? IM_COL32(52,96,150,255) : p.l.body,chosen ? p.l.lit : p.l.idle,chosen ? .12f : .05f);
        const Frame w=p.f.shifted(x,1.95f);
        if(i==0)shape(list,w,{{.2f,.25f},{.78f,.25f},{.78f,.40f},{.72f,.42f},{.80f,.66f},{.64f,.66f},{.55f,.42f},{.2f,.40f}},p.l.line);
        else if(i==1)shape(list,w,{{.08f,.28f},{.70f,.28f},{.76f,.33f},{.95f,.38f},{.94f,.56f},{.70f,.47f},{.62f,.48f},{.60f,.58f},{.52f,.58f},{.52f,.45f},{.40f,.45f},{.38f,.53f},{.18f,.53f},{.18f,.38f},{.08f,.37f}},p.l.line);
        else {
            shape(list,w,{{.10f,.26f},{.20f,.20f},{.30f,.26f},{.84f,.26f},{.90f,.22f},{.90f,.52f},{.84f,.48f},{.30f,.48f},{.20f,.54f},{.10f,.48f}},p.l.line);
            shape(list,w,{{.55f,.48f},{.68f,.48f},{.72f,.68f},{.60f,.68f}},p.l.line);
        }
    }
}
void draw_gun_action(ImDrawList& list,ImVec2 position,ImVec2 size,float phase,PromptStyle style) {
    Panel p(list,position,size,phase,style);if(!p.visible())return;
    const float take=part(p.t,.35f,.75f),gone=part(p.t,.68f,.78f);
    const Frame g=p.pistol(2.55f,1.9f,1.45f,kRear);
    ripple(p,g,kAtRear,part(p.t,.22f,.5f));
    if(gone<1) {   // an ammunition box, coming to the player
        const Frame b=p.f.shifted(mix(.9f,1.5f,take),mix(.95f,2.6f,take),mix(1,.55f,take));
        ring(list,b,0,0,.62f,faded(p.l.lit,1-take),.07f);
        shape(list,b,{{-.4f,-.18f},{.4f,-.18f},{.4f,.34f},{-.4f,.34f}},IM_COL32(96,140,84,255),p.l.line,.06f);
        for(float x:{-.22f,0.f,.22f})shape(list,b,{{x-.07f,-.18f},{x-.07f,-.34f},{x,-.44f},{x+.07f,-.34f},{x+.07f,-.18f}},kGold,p.l.seam,.04f);
    } else {   // got it
        const float r=part(p.t,.75f,1);
        for(int i=0;i<8;++i) {const float a=i*kPi/4;stroke(list,p.f,{{1.5f+std::cos(a)*(.2f+r*.25f),2.45f+std::sin(a)*(.2f+r*.2f)},{1.5f+std::cos(a)*(.4f+r*.3f),2.45f+std::sin(a)*(.4f+r*.1f)}},faded(kGold,1-r*.7f),.08f);}
    }
}
void draw_gun_knife(ImDrawList& list,ImVec2 position,ImVec2 size,float phase,PromptStyle style) {
    Panel p(list,position,size,phase,style);if(!p.visible())return;
    const float press=part(p.t,.02f,.25f),sweep=part(p.t,.35f,.7f)-part(p.t,.82f,1),fade=1-part(p.t,.7f,.82f);
    slash(p,2.3f,2.2f,1.8f,-kPi*.78f,mix(-kPi*.78f,-kPi*.22f,part(p.t,.35f,.7f)),p.t<.82f ? fade : 0);
    const float a=mix(-kPi*.72f,-kPi*.28f,sweep);   // the gun swings about the wrist
    const Frame g=p.f.placed(1.85f+std::cos(a)*.8f,2.33f+std::sin(a)*1.0f,1.07f,a+kPi/2);
    held_gun(list,g,p.l,press>0 ? kRear : 0);
    held(p,g,kAtRear,press);
}
void draw_gun_grenade(ImDrawList& list,ImVec2 position,ImVec2 size,float phase,PromptStyle style) {
    Panel p(list,position,size,phase,style);if(!p.visible())return;
    const float press=part(p.t,.02f,.25f),fly=part(p.t,.45f,.78f);
    const bool fire=p.t>=.38f && p.t<.92f;
    const Frame g=p.f.shifted(1.35f,1.28f,1.2f);
    held_gun(list,g,p.l,(press>0 ? kRear : 0)|(fire ? kTrigger : 0),Thumb::rest,fire ? 1.f : 0);
    held(p,g,kAtRear,press);
    ripple(p,g,kAtTrigger,part(p.t,.38f,.62f));
    if(p.t>=.45f && p.t<.78f) {
        const Frame n=p.f.shifted(mix(1.55f,.75f,fly),mix(1.65f,.75f,fly)-std::sin(fly*kPi)*.55f);
        dot(list,n,0,0,.23f,p.l.line);dot(list,n,0,0,.19f,IM_COL32(96,140,84,255));
        shape(list,n,{{-.09f,-.19f},{-.09f,-.31f},{.09f,-.31f},{.09f,-.19f}},p.l.idle,p.l.seam,.03f);
        stroke(list,n,{{.07f,-.30f},{.19f,-.26f},{.23f,-.12f}},p.l.line,.045f);
    } else if(p.t>=.78f)burst(p,.85f,1.03f,mix(1.6f,3.f,part(p.t,.78f,.92f)));
}
void draw_gun_shake(ImDrawList& list,ImVec2 position,ImVec2 size,float phase,PromptStyle style) {
    Panel p(list,position,size,phase,style);if(!p.visible())return;
    // strike the magazine again and again, or sweep the gun to and fro
    const float beat=p.t*2-std::floor(p.t*2),swing=std::sin(p.t*4*kPi);
    strike_step(list,p.f.shifted(.12f,.55f,.92f),p.l,beat,0);
    stroke(list,p.f,{{2.22f,.4f},{2.02f,2.5f}},p.l.idle,.06f);   // "or"
    held_gun(list,p.f.placed(2.86f+swing*.1f,1.35f,.80f,swing*.42f),p.l,0);
    for(int side:{0,1})crease(list,p.f,{{2.35f+side*1.0f,.72f-side*.1f},{2.5f+side*.72f,.55f-side*.05f},{2.68f+side*.38f,.45f}},faded(IM_COL32_WHITE,.35f+.5f*(side ? swing : -swing)),.05f);
}
void draw_gun_pause(ImDrawList& list,ImVec2 position,ImVec2 size,float phase,PromptStyle style) {
    Panel p(list,position,size,phase,style);if(!p.visible())return;
    const float x=part(p.t,.1f,.45f);
    const Frame g=p.pistol(2.0f,1.0f,1.55f,kFront);
    ripple(p,g,kAtFront,x);ripple(p,g,kAtFront,part(p.t,.55f,.9f));
    // pause
    const bool on=p.t>=.15f;
    for(float bx:{.85f,1.17f})shape(list,p.f,{{bx,2.05f},{bx+.2f,2.05f},{bx+.2f,2.75f},{bx,2.75f}},on ? p.l.lit : p.l.idle,p.l.seam,.05f);
    stroke(list,p.f,{{2.15f,2.0f},{1.85f,2.8f}},p.l.idle,.06f);
    // the second player joins
    const Frame who=p.f.shifted(2.85f,2.4f);const ImU32 colour=between(p.t,.15f,.55f) ? p.l.idle : kPlayer[1];
    dot(list,who,0,-.2f,.21f,p.l.line);dot(list,who,0,-.2f,.17f,colour);
    shape(list,who,{{-.34f,.38f},{-.30f,.14f},{-.14f,.04f},{.14f,.04f},{.30f,.14f},{.34f,.38f}},colour,p.l.line,.05f);
    stroke(list,who,{{.55f,.02f},{.55f,.34f}},p.l.line,.08f);stroke(list,who,{{.39f,.18f},{.71f,.18f}},p.l.line,.08f);
}
void draw_gun_two_players(ImDrawList& list,ImVec2 position,ImVec2 size,float phase,PromptStyle style) {
    Panel p(list,position,size,phase,style);if(!p.visible())return;
    screen(list,p.f,.95f,.1f,3.05f,1.25f,p.l);
    for(unsigned i=0;i<2;++i) {
        const float a=p.t*2*kPi+i*kPi,x=(i ? 2.45f : 1.55f)+std::cos(a)*.22f,y=.66f+std::sin(a)*.2f;
        reticle(p,x,y,.17f,kPlayer[i]);
        const float cx=i ? 3.0f : 1.0f;
        // each gun aims at its own reticle, pointing inwards
        const int first=list.VtxBuffer.Size;
        p.pistol(cx,1.92f,.85f,0,.45f+(y-.66f)*.3f);
        if(!i)mirror(list,first,p.f.at(cx,0).x,-1);
        digit(p,cx,2.76f,i);
    }
}
std::span<const GunPicture> gun_pictures() {
    static constexpr GunPicture all[]={{"aim-shoot",draw_gun_aim_shoot},{"reload-magazine",draw_gun_reload_magazine},{"reload-button",draw_gun_reload_button},
        {"reload-shoot-off",draw_gun_reload_shoot_off},{"reload-aim-off",draw_gun_reload_aim_off},{"look",draw_gun_look},{"next-weapon",draw_gun_next_weapon},
        {"action",draw_gun_action},{"knife",draw_gun_knife},{"grenade",draw_gun_grenade},{"shake",draw_gun_shake},{"pause",draw_gun_pause},{"two-players",draw_gun_two_players}};
    return all;
}
}
