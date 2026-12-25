#include "light_gun_config.h"
#include <stdexcept>
namespace uc {
namespace {
using Json=nlohmann::ordered_json;
constexpr const char* kReloads[]={"magazine","button"};
constexpr const char* kOffscreen[]={"off","shoot","aim"};
constexpr const char* kEdges[]={"any","bottom"};
[[noreturn]] void invalid(const std::string& message) { throw std::invalid_argument("config: lightgun: "+message); }
template<size_t N> size_t choice(const Json& value,const char* const (&names)[N],const char* key) {
    if(value.is_string()) for(size_t i=0;i<N;++i) if(value.get_ref<const std::string&>()==names[i]) return i;
    invalid(std::string("invalid ")+key);
}
}
const Bindings& first_gun_bindings() {
    static const Bindings table=[] {
        const auto gun=[](GunButton b) { return Binding{BindingKind::physical,{PhysicalKind::gun_button,uint16_t(b)},{}}; };
        Bindings t=default_gun_bindings();
        t[size_t(Action::interact)]={gun(GunButton::rear)}; t[size_t(Action::back)]={gun(GunButton::rear)};
        t[size_t(Action::knife)].clear(); t[size_t(Action::grenade)].clear(); t[size_t(Action::pause)]={gun(GunButton::front)};
        return t;
    }();
    return table;
}
std::optional<std::string> validate_light_gun(const GunSettings& s) {
    for(const auto r:s.reload) if(r>GunReload::button) return "invalid reload";
    for(const auto o:s.offscreen) if(o>GunOffscreen::aim) return "invalid offscreen";
    if(s.edge_size<kGunEdgeMin || s.edge_size>kGunEdgeMax) return "edge_size must be 1..20";
    return validate_gun_bindings(s.bindings);
}
GunSettings light_gun_from_config(const ConfigDocument& document) {
    GunSettings s;
    const auto at=document.properties.find("lightgun");
    if(at==document.properties.end()) return s;
    if(!at->is_object()) invalid("must be an object");
    for(auto i=at->begin();i!=at->end();++i) {
        const Json& value=i.value();
        if(i.key()=="reload") {   // one word: for both players
            if(value.is_array() && value.size()!=s.reload.size()) invalid("reload must list both players");
            for(size_t n=0;n<s.reload.size();++n) s.reload[n]=GunReload(choice(value.is_array() ? value[n] : value,kReloads,"reload"));
        }
        else if(i.key()=="edge") s.bottom_only=choice(value,kEdges,"edge")==1;
        else if(i.key()=="edge_size") {
            if(!value.is_number_unsigned() || value.get<uint64_t>()<kGunEdgeMin || value.get<uint64_t>()>kGunEdgeMax) invalid("edge_size must be 1..20");
            s.edge_size=value.get<uint32_t>();
        } else if(i.key()=="recoil") {
            if(!value.is_boolean()) invalid("recoil must be true or false");
            s.recoil=value.get<bool>();
        } else if(i.key()=="bindings") {
            try { s.bindings=bindings_from_json(value,s.bindings); } catch(const Json::exception& error) { invalid(error.what()); }
            if(auto error=validate_gun_bindings(s.bindings)) invalid(*error);
            if(s.bindings==first_gun_bindings()) s.bindings=default_gun_bindings();   // saved by an older version, never changed by the player
            keep_gun_reload(s.bindings);
        } else if(i.key()=="offscreen") {
            if(!value.is_array() || value.size()!=s.offscreen.size()) invalid("offscreen must list both players");
            for(size_t n=0;n<s.offscreen.size();++n) s.offscreen[n]=GunOffscreen(choice(value[n],kOffscreen,"offscreen"));
        } else invalid("unknown field "+i.key());
    }
    return s;
}
void store_light_gun(ConfigDocument& document,const GunSettings& s) {
    if(auto error=validate_light_gun(s)) invalid(*error);
    Json offscreen=Json::array();
    Json reload=Json::array();
    for(const auto r:s.reload) reload.push_back(kReloads[size_t(r)]);
    for(const auto o:s.offscreen) offscreen.push_back(kOffscreen[size_t(o)]);
    document.properties["lightgun"]={{"reload",reload},{"offscreen",offscreen},{"edge",kEdges[s.bottom_only]},{"edge_size",s.edge_size},{"recoil",s.recoil},{"bindings",bindings_to_json(s.bindings)}};
}
}
