#include "check.h"
#include "control_choice.h"
#include "device_texts.h"
#include "text/txtres.h"
#include "txtres_fixture.h"
#include <map>
#include <random>
#include <set>
#include <string>
using namespace uc;
namespace {
constexpr const char* kLanguages[]={"us","jp","fr","ge","it","sp"};
constexpr DeviceText kKinds[]={DeviceText::any,DeviceText::mouse,DeviceText::gun,DeviceText::gun_slap,DeviceText::gun_shoot_off,DeviceText::gun_aim_off,DeviceText::gun_moved};
std::vector<std::string> split(const std::string& text) {
    std::vector<std::string> lines(1);
    for(const char c:text) if(c=='\n') lines.emplace_back(); else lines.back()+=c;
    return lines;
}
// No text of the port names the original controllers, in any language, and every one fits the game's text box.
void words() {
    std::set<std::pair<uint32_t,DeviceText>> seen; std::set<uint32_t> neutral;
    for(const auto& row:device_text_rows()) {
        CHECK(seen.insert({row.id,row.kind}).second && row.id<1u<<24);
        if(row.kind==DeviceText::any) neutral.insert(row.id);
        for(const char* text:row.lines) {
            const std::string all(text);
            for(const char* word:{"Wii","Nunchuk","Nunchuck","Zapper","リモコン","ヌンチャク","ザッパー"}) CHECK(all.find(word)==std::string::npos);
        }
    }
    for(const auto& [id,kind]:seen) if(kind>DeviceText::gun) CHECK(neutral.count(id) && seen.count({id,DeviceText::gun}));   // how a gun reloads: something to fall back on
}
// Files with a random part of the port's ids among random others: the other texts do not change, and every id the game can be sent to is in the file.
void files() {
    std::mt19937 random(20261224);
    std::set<uint32_t> known; for(const auto& row:device_text_rows()) known.insert(row.id);
    for(int round=0;round<300;++round) {
        std::map<uint32_t,txtres_fixture::Rec> records;
        for(const auto id:known) records[id]={id,random()%3 ? "" : "VO_"+std::to_string(id),{"Wii Remote"}};
        for(unsigned n=random()%200;n--;) {
            const uint32_t id=1+random()%5000; if(known.count(id)) continue;
            auto& r=records[id]={id,random()%3 ? "" : "VO_"+std::to_string(id),{}};
            for(unsigned l=1+random()%4;l--;) r.lines.push_back(std::string(random()%50,char('a'+random()%26)));
        }
        std::vector<txtres_fixture::Rec> list; for(const auto& [id,r]:records) list.push_back(r);
        const auto file=txtres_fixture::make_txtres(list);
        const unsigned language=random()%6;
        const auto bytes=with_device_texts(file,kLanguages[language]);
        std::string error; const auto read=mods::read_txtres(bytes,error);
        CHECK(read);
        std::map<uint32_t,std::vector<std::string>> out; for(const auto& r:*read) out[r.id]=r.lines;
        for(const auto& r:list) {
            if(!known.count(r.id)) CHECK(out.at(r.id)==r.lines);
            for(const auto kind:kKinds) {
                const auto id=device_text_id(r.id,kind); CHECK(out.count(id));
                if(!known.count(r.id)) CHECK(id==r.id);
            }
        }
        for(const auto& row:device_text_rows()) CHECK(out.at(device_text_id(row.id,row.kind))==split(row.lines[language]));
        // a damaged file comes back as it was
        auto broken=file; broken.resize(random()%16); CHECK(with_device_texts(broken,"us")==broken);
    }
}
// Any sequence of presses on the page: the button that is lit is the one pressed last, for each player, and the other player's settings stay.
void choices() {
    std::mt19937 random(7);
    GunSettings gun; auto table=default_bindings();
    for(int step=0;step<2000;++step) {
        const unsigned player=random()%2,choice=random()%3; const auto before=gun;
        if(random()%8==0) gun.offscreen[player]=GunOffscreen(random()%3);   // changed in the port's own menu meanwhile
        choose_gun_reload(gun,player,choice);
        CHECK(gun_choice(gun,player)==choice);
        CHECK(gun.reload[!player]==before.reload[!player] && gun.offscreen[!player]==before.offscreen[!player]);
        const bool swapped=random()%2;
        if(shoot_and_action_swapped(table,default_bindings())!=swapped) swap_shoot_and_action(table);
        CHECK(shoot_and_action_swapped(table,default_bindings())==swapped && (table==default_bindings())==!swapped);
    }
}
}
int main() { words(); files(); choices(); std::puts("ok"); }
