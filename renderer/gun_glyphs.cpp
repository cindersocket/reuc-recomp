#include "gun_glyphs.h"
#include "gun_shapes.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
namespace uc {
namespace gun_draw {
Look look(PromptStyle style) {   // the mouse icon's colours, so the two sets belong together
    if(style==PromptStyle::sculpted)return {IM_COL32(45,49,55,255),IM_COL32(135,240,245,255),IM_COL32(112,119,128,255),IM_COL32(20,22,25,255),IM_COL32_WHITE,IM_COL32(135,240,245,255),.066f};
    return {IM_COL32(88,88,88,255),IM_COL32_WHITE,IM_COL32(158,158,158,255),IM_COL32(20,22,25,255),IM_COL32_WHITE,IM_COL32_WHITE,.09f};
}
// A closed outline, convex or not, in either winding.
void shape(ImDrawList& list,const Frame& f,std::initializer_list<ImVec2> points,ImU32 fill,ImU32 edge,float width) {
    if(edge) {   // under the fill: at text size an edge drawn over a small part would eat it
        for(auto p:points)list.PathLineTo(f.at(p.x,p.y));
        list.PathStroke(edge,ImDrawFlags_Closed,width*f.unit);
    }
    for(auto p:points)list.PathLineTo(f.at(p.x,p.y));
    auto& path=list._Path;
    float area=0;for(int i=0;i<path.Size;++i) {const auto a=path[i],b=path[(i+1)%path.Size];area+=a.x*b.y-b.x*a.y;}
    if(area<0)std::reverse(path.begin(),path.end());
    list.PathFillConcave(fill);
}
void stroke(ImDrawList& list,const Frame& f,std::initializer_list<ImVec2> points,ImU32 color,float width) {
    for(auto p:points)list.PathLineTo(f.at(p.x,p.y));
    list.PathStroke(color,0,width*f.unit);
}
void dot(ImDrawList& list,const Frame& f,float x,float y,float r,ImU32 color) {list.AddCircleFilled(f.at(x,y),r*f.unit,color,24);}
// A straight arrow from tail to tip, edged dark so it reads over the gun and over the game.
void arrow(ImDrawList& list,const Frame& f,ImVec2 tail,ImVec2 tip,float width,const Look& l) {
    const float dx=tip.x-tail.x,dy=tip.y-tail.y,length=std::hypot(dx,dy);
    if(length<=0)return;
    const float ux=dx/length,uy=dy/length,head=std::min(length*.6f,width*1.7f);
    const auto p=[&](float along,float side) {return ImVec2{tail.x+ux*along-uy*side,tail.y+uy*along+ux*side};};
    shape(list,f,{p(0,width/2),p(length-head,width/2),p(length-head,width*1.25f),p(length,0),p(length-head,-width*1.25f),p(length-head,-width/2),p(0,-width/2)},l.arrow,l.seam,.06f);
}
void gun(ImDrawList& list,const Frame& f,const Look& l,unsigned lit,float magazine) {
    const float s=l.stroke;
    // trigger guard: a loop, drawn as two strokes so the hole stays open
    const std::initializer_list<ImVec2> guard={{.50f,.47f},{.53f,.68f},{.62f,.76f},{.91f,.76f}};
    stroke(list,f,guard,l.line,.04f+s);
    stroke(list,f,guard,l.body,.04f);
    // the hat: a cap on a stem at the rear, above the grip
    stroke(list,f,{{1.12f,.27f},{1.24f,.18f}},l.line,.128f);
    dot(list,f,1.25f,.17f,.115f+s/4,l.line);
    dot(list,f,1.25f,.17f,.115f-s/4,l.body);
    dot(list,f,1.25f,.17f,.055f,l.idle);
    // the magazine, out of the grip by `magazine` along the grip's slope
    const float mx=magazine*.3f,my=magazine;
    const bool strike=lit&(1u<<3);
    if(magazine>.02f)shape(list,f,{{.99f+mx*.2f,.82f},{1.23f+mx*.2f,.80f},{1.27f+mx,.87f+my},{.97f+mx,.89f+my}},l.idle,l.line,s);
    // slide, sights, dust cover and grip in one outline
    shape(list,f,{{.03f,.12f},{.06f,.05f},{.15f,.05f},{.18f,.11f},{1.00f,.11f},{1.03f,.05f},{1.13f,.05f},{1.15f,.11f},{1.19f,.15f},{1.17f,.33f},{1.25f,.37f},{1.16f,.47f},
                  {1.29f,.86f},{.94f,.89f},{.82f,.54f},{.58f,.51f},{.08f,.51f},{.07f,.34f},{.03f,.32f}},l.body,l.line,s);
    stroke(list,f,{{.09f,.29f},{1.14f,.29f}},l.seam,.03f);   // where the slide rides on the frame
    for(float x:{.90f,.98f,1.06f})stroke(list,f,{{x,.14f},{x+.02f,.26f}},l.seam,.025f);   // the slide's grooves
    // the magazine's foot: the big button the palm strikes
    if(magazine<0) {}
    else if(strike)shape(list,f,{{.87f+mx,.83f+my},{1.34f+mx,.79f+my},{1.39f+mx,.95f+my},{1.35f+mx,.99f+my},{.91f+mx,1.f+my},{.87f+mx,.96f+my}},l.lit,l.line,s);
    else shape(list,f,{{.91f+mx,.87f+my},{1.32f+mx,.84f+my},{1.36f+mx,.95f+my},{1.33f+mx,.98f+my},{.95f+mx,1.f+my},{.91f+mx,.96f+my}},l.idle,l.line,s);
    // trigger: lit it is far bigger than life
    if(lit&1u)shape(list,f,{{.64f,.47f},{.84f,.47f},{.79f,.56f},{.79f,.64f},{.85f,.75f},{.80f,.81f},{.66f,.73f},{.60f,.61f}},l.lit,l.seam,.065f);
    else shape(list,f,{{.69f,.51f},{.78f,.51f},{.74f,.59f},{.77f,.69f},{.70f,.66f},{.67f,.58f}},l.line);
    // the three small buttons: all shown dim, so "which of them" reads by its place; the one meant is drawn far bigger than life
    const ImVec2 buttons[3]={{.99f,.50f},{.21f,.40f},{.50f,.40f}};   // magazine release (code 1), front (2), rear (5)
    const unsigned codes[3]={1,2,5};
    for(int i=0;i<3;++i)if(!(lit&(1u<<codes[i])))dot(list,f,buttons[i].x,buttons[i].y,.052f,l.idle);
    for(int i=0;i<3;++i)if(lit&(1u<<codes[i])) {dot(list,f,buttons[i].x,buttons[i].y,.165f,l.seam);dot(list,f,buttons[i].x,buttons[i].y,.128f,l.lit);}
    if(lit&(1u<<4)) {dot(list,f,1.25f,.17f,.135f,l.seam);dot(list,f,1.25f,.17f,.11f,l.lit);dot(list,f,1.25f,.17f,.04f,l.seam);}
}
// Catmull-Rom through the points: hands have no corners.
static void smooth(ImDrawList& list,const Frame& f,std::initializer_list<ImVec2> points,bool closed) {
    const int n=int(points.size());const ImVec2* p=points.begin();
    const auto at=[&](int i) {return closed ? p[(i%n+n)%n] : p[std::clamp(i,0,n-1)];};
    constexpr int kSteps=5;
    for(int i=0;i<(closed ? n : n-1);++i) {
        const ImVec2 a=at(i-1),b=at(i),c=at(i+1),d=at(i+2);
        for(int k=0;k<kSteps;++k) {
            const float t=float(k)/kSteps,u=t*t,v=u*t;
            const auto mix=[&](float a,float b,float c,float d) {return .5f*(2*b+(c-a)*t+(2*a-5*b+4*c-d)*u+(3*b-a-3*c+d)*v);};
            list.PathLineTo(f.at(mix(a.x,b.x,c.x,d.x),mix(a.y,b.y,c.y,d.y)));
        }
    }
    if(!closed)list.PathLineTo(f.at(p[n-1].x,p[n-1].y));
}
void curve(ImDrawList& list,const Frame& f,std::initializer_list<ImVec2> points,ImU32 fill,ImU32 edge,float width) {
    smooth(list,f,points,true);list.PathStroke(edge,ImDrawFlags_Closed,width*f.unit);
    smooth(list,f,points,true);
    auto& path=list._Path;
    float area=0;for(int i=0;i<path.Size;++i) {const auto a=path[i],b=path[(i+1)%path.Size];area+=a.x*b.y-b.x*a.y;}
    if(area<0)std::reverse(path.begin(),path.end());
    list.PathFillConcave(fill);
}
void crease(ImDrawList& list,const Frame& f,std::initializer_list<ImVec2> points,ImU32 color,float width) {smooth(list,f,points,false);list.PathStroke(color,0,width*f.unit);}
constexpr ImU32 kHand=IM_COL32(244,244,242,255);
constexpr float kInk=.07f,kLine=.022f;
void grip_hand_back(ImDrawList& list,const Frame& f,const Look& l,float cuff) {
    if(cuff>0) {   // the sleeve, beyond the wrist
        shape(list,f,{{1.70f,.63f},{1.98f,.78f},{1.76f,1.24f},{1.47f,1.09f}},l.idle,l.line,.05f);
        crease(list,f,{{1.76f,.68f},{1.54f,1.12f}},l.seam,kLine);
    }
    curve(list,f,{{1.06f,.44f},{1.16f,.36f},{1.28f,.37f},{1.42f,.47f},{1.56f,.58f},{1.71f,.68f},{1.68f,.86f},{1.53f,1.03f},{1.38f,.98f},{1.27f,.91f},{1.14f,.80f}},kHand,l.seam,kInk);
    crease(list,f,{{1.60f,.68f},{1.55f,.79f},{1.48f,.88f}},l.idle,kLine);   // the wrist's fold
}
void grip_hand_front(ImDrawList& list,const Frame& f,const Look& l,Thumb thumb,float press) {
    // the first finger, through the guard on the trigger
    const Frame t=f.shifted(.70f+press*.045f,.60f);
    curve(list,t,{{-.055f,-.025f},{-.01f,-.05f},{.08f,-.05f},{.18f,-.04f},{.18f,.05f},{.08f,.05f},{-.01f,.045f},{-.055f,.02f}},kHand,l.seam,kInk*.8f);
    // three fingers come round the front of the grip and end on this side; the lowest is the shortest
    const float reach[3]={.30f,.28f,.23f};
    for(int i=2;i>=0;--i) {
        const Frame g=f.shifted(.80f+i*.034f,.585f+i*.098f);const float r=reach[i];
        curve(list,g,{{-.06f,.0f},{-.02f,-.045f},{.10f,-.045f},{r-.05f,-.03f},{r,.015f},{r-.03f,.062f},{.12f,.055f},{0,.058f},{-.05f,.04f}},kHand,l.seam,kInk*.8f);
        crease(list,g,{{.055f,-.02f},{.065f,.03f}},l.idle,kLine);
    }
    // the thumb, out of the web behind the grip
    if(thumb==Thumb::rest) {
        curve(list,f,{{1.30f,.42f},{1.20f,.365f},{1.05f,.375f},{.90f,.38f},{.79f,.385f},{.755f,.425f},{.80f,.465f},{.93f,.475f},{1.04f,.50f},{1.13f,.58f},{1.21f,.70f},{1.29f,.62f}},kHand,l.seam,kInk*.8f);
        crease(list,f,{{.95f,.40f},{.955f,.45f}},l.idle,kLine);
        crease(list,f,{{1.14f,.45f},{1.21f,.53f},{1.235f,.62f}},l.idle,kLine);
    } else {   // bent at the joint, the tip down on the release
        curve(list,f,{{1.31f,.44f},{1.25f,.36f},{1.15f,.335f},{1.06f,.375f},{.98f,.425f},{.945f,.475f},{.965f,.525f},{1.02f,.53f},{1.09f,.49f},{1.14f,.52f},{1.18f,.62f},{1.23f,.71f},{1.30f,.62f}},kHand,l.seam,kInk*.8f);
        crease(list,f,{{1.10f,.385f},{1.13f,.425f}},l.idle,kLine);
        crease(list,f,{{1.20f,.47f},{1.24f,.56f},{1.25f,.63f}},l.idle,kLine);
    }
}
void striking_hand(ImDrawList& list,const Frame& gun,const Look& l,float x,float y) {
    const Frame f=gun.shifted(x,y);
    shape(list,f,{{-.19f,.52f},{.27f,.50f},{.31f,.74f},{-.20f,.77f}},l.idle,l.line,.05f);   // sleeve
    crease(list,f,{{-.185f,.59f},{.285f,.57f}},l.seam,kLine);
    // the far fingers, a little lower, then the hand with the first finger
    curve(list,f,{{-.30f,.10f},{-.52f,.05f},{-.70f,.02f},{-.80f,.03f},{-.82f,.08f},{-.74f,.12f},{-.56f,.17f},{-.34f,.24f}},kHand,l.seam,kInk);
    curve(list,f,{{.20f,.11f},{.13f,.025f},{0,.0f},{-.14f,.035f},{-.28f,.05f},{-.42f,.0f},{-.58f,-.045f},{-.74f,-.10f},{-.82f,-.095f},{-.83f,-.04f},{-.72f,.015f},{-.56f,.07f},{-.42f,.125f},{-.30f,.20f},{-.19f,.30f},
                  {-.14f,.40f},{-.14f,.54f},{.22f,.53f},{.20f,.40f},{.225f,.25f}},kHand,l.seam,kInk);
    crease(list,f,{{-.44f,.035f},{-.42f,.085f}},l.idle,kLine);crease(list,f,{{-.63f,-.03f},{-.62f,.02f}},l.idle,kLine);   // the finger's joints
    crease(list,f,{{-.11f,.41f},{.02f,.43f},{.13f,.41f}},l.idle,kLine);   // the wrist's fold
    // the thumb and its ball, on this side
    curve(list,f,{{.12f,.14f},{.0f,.085f},{-.12f,.10f},{-.24f,.07f},{-.35f,.03f},{-.42f,.045f},{-.41f,.10f},{-.30f,.155f},{-.18f,.20f},{-.09f,.29f},{.02f,.33f}},kHand,l.seam,kInk*.75f);
    curve(list,f,{{.15f,.15f},{.03f,.09f},{-.03f,.2f},{.0f,.32f},{.12f,.32f}},kHand,kHand,.01f);   // it grows out of the palm: no line at the root
    crease(list,f,{{-.24f,.085f},{-.23f,.135f}},l.idle,kLine);
}
void struck_gun(ImDrawList& list,const Frame& f,const Look& l) {
    const Frame g=f.shifted(.02f,0,.72f);
    gun(list,g,l,1u<<3);
    arrow(list,f,{.86f,.94f},{.81f,.68f},.15f,l);
}
void cycle(ImDrawList& list,const Frame& f,float x,float y,float r,const Look& l) {
    const float from=-kPi*.15f,to=kPi*1.45f,k=r/.22f;
    for(int pass:{0,1}) {
        list.PathArcTo(f.at(x,y),r*f.unit,from,to,24);
        list.PathStroke(pass ? l.arrow : l.seam,0,(pass ? .085f : .125f)*k*f.unit);
    }
    const ImVec2 end{x+std::cos(to)*r,y+std::sin(to)*r};
    const float tx=-std::sin(to),ty=std::cos(to),nx=std::cos(to),ny=std::sin(to);
    shape(list,f,{{end.x+nx*.13f*k,end.y+ny*.13f*k},{end.x+tx*.19f*k,end.y+ty*.19f*k},{end.x-nx*.13f*k,end.y-ny*.13f*k}},l.arrow,l.seam,.045f*k);
}
// The hat seen from behind, large: eight arrows around the cap (the four straight ones long, the diagonals short). lit: a bit per direction, clockwise from up; pressed: the cap itself.
void hat(ImDrawList& list,const Frame& f,float x,float y,const Look& l,unsigned lit,bool pressed) {
    for(int i=0;i<8;++i) {
        const float a=-kPi/2+i*kPi/4,ux=std::cos(a),uy=std::sin(a),reach=i&1 ? .40f : .49f,base=.27f,half=i&1 ? .08f : .15f;
        shape(list,f,{{x+ux*reach,y+uy*reach},{x+ux*base-uy*half,y+uy*base+ux*half},{x+ux*base+uy*half,y+uy*base-ux*half}},
              lit&(1u<<i) ? l.arrow : l.idle,l.seam,.05f);
    }
    dot(list,f,x,y,.23f,l.line);dot(list,f,x,y,.19f,l.body);
    dot(list,f,x,y,.12f,pressed ? l.lit : l.idle);dot(list,f,x,y,.045f,l.seam);
}
void screen(ImDrawList& list,const Frame& f,float x0,float y0,float x1,float y1,const Look& l) {
    const float middle=(x0+x1)/2;
    shape(list,f,{{middle-.07f,y1},{middle+.07f,y1},{middle+.16f,y1+.12f},{middle-.16f,y1+.12f}},l.line);
    shape(list,f,{{x0,y0},{x1,y0},{x1,y1},{x0,y1}},l.line);
    const float b=.065f;
    shape(list,f,{{x0+b,y0+b},{x1-b,y0+b},{x1-b,y1-b},{x0+b,y1-b}},IM_COL32(52,96,150,255));
}
void flash(ImDrawList& list,const Frame& f,float x,float y,const Look& l) {
    shape(list,f,{{x+.15f,y},{x+.03f,y-.05f},{x+.08f,y-.22f},{x-.04f,y-.08f},{x-.17f,y-.14f},{x-.09f,y},{x-.17f,y+.14f},{x-.04f,y+.08f},{x+.08f,y+.22f},{x+.03f,y+.05f}},
          IM_COL32(255,205,60,255),l.seam,.05f);
}
void to_and_fro(ImDrawList& list,const Frame& f,float cx,float cy,float radius,float middle,ImU32 color) {
    list.PathArcTo(f.at(cx,cy),radius*f.unit,middle-kPi*.25f,middle+kPi*.25f,16);
    list.PathStroke(color,0,.085f*f.unit);
    for(int end:{-1,1}) {   // a head at both ends
        const float a=middle+end*kPi*.25f,px=cx+std::cos(a)*radius,py=cy+std::sin(a)*radius,tx=-std::sin(a)*end,ty=std::cos(a)*end;
        shape(list,f,{{px+std::cos(a)*.11f,py+std::sin(a)*.11f},{px+tx*.15f,py+ty*.15f},{px-std::cos(a)*.11f,py-std::sin(a)*.11f}},color);
    }
}
Frame fit(ImVec2 position,ImVec2 size,float aspect) {
    const float unit=std::max(0.f,std::min(size.y,size.x/aspect));
    return {{position.x+(size.x-unit*aspect)/2,position.y+(size.y-unit)/2},unit};
}
}
using namespace gun_draw;
float gun_glyph_aspect(uint16_t code) {
    switch(code) {
    case kGunGlyphMagazineReload: return 3.07f;
    case kGunGlyphStrikeReload: return 1.75f;
    case kGunGlyphShootReload: return 2.45f;
    case kGunGlyphAimReload: return 1.65f;
    case kGunGlyphHatLook: case kGunGlyphHatUp: case kGunGlyphHatDown: case kGunGlyphHatLeft: case kGunGlyphHatRight: return 2.3f;
    case 3: return 1.13f;
    default: return code<kGunReload ? 1.46f : 1.f;
    }
}
float gun_motion_aspect() { return 1.95f; }
void draw_gun_glyph(ImDrawList& list,ImVec2 position,ImVec2 size,uint16_t code,PromptStyle style) {
    if(code>=kGunGlyphCount)return;
    const Frame f=fit(position,size,gun_glyph_aspect(code));
    if(f.unit<=0)return;
    const Look l=look(style);
    switch(code) {
    case kGunGlyphMagazineReload:   // first the release, then the strike
        gun(list,f.shifted(.02f,.13f,.82f),l,1u<<1);
        arrow(list,f,{1.21f,.5f},{1.66f,.5f},.13f,l);
        struck_gun(list,f.shifted(1.93f,0),l);
        break;
    case 3: struck_gun(list,f,l);break;
    case kGunGlyphStrikeReload:
        struck_gun(list,f,l);
        cycle(list,f,1.40f,.45f,.22f,l);
        break;
    case kGunGlyphShootReload:   // the muzzle turned away from the screen, a shot, the trigger lit
        gun(list,f.shifted(.40f,.14f,.8f),l,1u<<0);
        flash(list,f,.26f,.38f,l);
        screen(list,f,1.55f,.10f,2.42f,.78f,l);
        break;
    case kGunGlyphAimReload: {   // the screen above, the gun dipped below its lower edge
        screen(list,f,.03f,.03f,1.02f,.52f,l);
        gun(list,f.placed(1.11f,.59f,.62f,-kPi*.24f),l,0);
        arrow(list,f,{.34f,.60f},{.34f,.93f},.12f,l);
        break;
    }
    case kGunGlyphHatLook: case kGunGlyphHatUp: case kGunGlyphHatDown: case kGunGlyphHatLeft: case kGunGlyphHatRight: {   // the gun with the hat lit, and the hat large
        gun(list,f.shifted(.02f,.1f,.86f),l,1u<<4);
        const unsigned lit=code==kGunGlyphHatLook ? 0xFFu : code==kGunGlyphHatUp ? 1u : code==kGunGlyphHatRight ? 1u<<2 : code==kGunGlyphHatDown ? 1u<<4 : 1u<<6;
        hat(list,f.shifted(1.77f,.5f,.91f),0,0,l,lit,false);
        break;
    }
    default: gun(list,f.shifted((1.46f-kGunWidth*.94f)/2,.01f,.94f),l,1u<<code);break;
    }
}
void draw_gun_motion_icon(ImDrawList& list,ImVec2 position,ImVec2 size,PromptStyle style) {
    const Frame f=fit(position,size,gun_motion_aspect());
    if(f.unit<=0)return;
    const Look l=look(style);
    gun(list,f.shifted(.42f,.11f,.8f),l,0);
    const ImU32 color=style==PromptStyle::sculpted ? IM_COL32(90,190,255,255) : l.arrow;   // the other devices' turning arrows
    to_and_fro(list,f,.53f,.5f,.4f,kPi,color);
    to_and_fro(list,f,1.42f,.5f,.4f,0,color);
}
}
