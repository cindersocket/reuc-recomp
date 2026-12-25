#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
namespace uc {
struct DisplayInfo { uint32_t id=0; std::string name; int x=0,y=0,w=0,h=0; bool primary=false; uint32_t refresh=0; bool operator==(const DisplayInfo&) const=default; };   // the place on the desktop in SDL's points; refresh: pictures a second, 0 = unknown
// How config.json names a monitor: "name|x,y|WxH". SDL's ids change between two starts, and two monitors of one model differ only in their place.
std::string display_key(const DisplayInfo&);
// The monitor a saved key means now: the same one, else the only one of that name (it was moved or has another resolution), else the main one. An empty key is the main one. -1 without monitors.
int choose_display(const std::vector<DisplayInfo>&,std::string_view key);
std::vector<DisplayInfo> connected_displays();   // the main thread only (SDL)
}
