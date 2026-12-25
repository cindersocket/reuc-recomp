#include "display_choice.h"
#include <SDL3/SDL.h>
#include <algorithm>
namespace uc {
std::string display_key(const DisplayInfo& d) {
    std::string name=d.name;
    std::replace(name.begin(),name.end(),'|','/');
    return name.substr(0,180)+"|"+std::to_string(d.x)+","+std::to_string(d.y)+"|"+std::to_string(d.w)+"x"+std::to_string(d.h);
}
int choose_display(const std::vector<DisplayInfo>& displays,std::string_view key) {
    if(displays.empty()) return -1;
    const auto main=std::find_if(displays.begin(),displays.end(),[](const DisplayInfo& d) { return d.primary; });
    const int fallback=main==displays.end() ? 0 : int(main-displays.begin());
    if(key.empty()) return fallback;
    int named=-1,count=0;
    const auto name_of=[](std::string_view k) { return k.substr(0,k.find('|')); };
    for(size_t i=0;i<displays.size();++i) {
        const auto own=display_key(displays[i]);
        if(own==key) return int(i);
        if(name_of(own)==name_of(key)) { named=int(i); ++count; }
    }
    return count==1 ? named : fallback;
}
std::vector<DisplayInfo> connected_displays() {
    std::vector<DisplayInfo> result;
    int count=0; const auto main=SDL_GetPrimaryDisplay();
    SDL_DisplayID* ids=SDL_GetDisplays(&count);
    for(int i=0;ids && i<count;++i) {
        SDL_Rect r{};
        if(!SDL_GetDisplayBounds(ids[i],&r)) continue;
        const char* name=SDL_GetDisplayName(ids[i]);
        const auto* mode=SDL_GetCurrentDisplayMode(ids[i]);
        result.push_back({ids[i],name ? name : "",r.x,r.y,r.w,r.h,ids[i]==main,mode ? uint32_t(mode->refresh_rate+.5f) : 0});
    }
    SDL_free(ids);
    return result;
}
}
