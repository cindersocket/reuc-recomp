#include "light_gun_sysfs.h"
#include "light_gun.h"
#include <algorithm>
#include <fstream>
#include <iterator>
#include <optional>
#include <string_view>
#include <unistd.h>
namespace lightgun {
namespace {
namespace fs=std::filesystem;
std::optional<unsigned> number(const fs::path& file,int base) {
    std::ifstream in(file); std::string text; in>>text;
    unsigned value=0;
    if(text.empty() || text.size()>5) return std::nullopt;
    for(const char c:text) {
        const int digit=c>='0' && c<='9' ? c-'0' : c>='a' && c<='f' ? c-'a'+10 : c>='A' && c<='F' ? c-'A'+10 : 99;
        if(digit>=base) return std::nullopt;
        value=value*unsigned(base)+unsigned(digit);
    }
    return value;
}
bool numbered(std::string_view name,std::string_view prefix) {
    return name.size()>prefix.size() && name.starts_with(prefix) && std::all_of(name.begin()+std::ptrdiff_t(prefix.size()),name.end(),[](char c) { return c>='0' && c<='9'; });
}
// The first directory called one of `prefixes` and a number below `at`. Links are not followed: they lead back up.
std::string find_below(const fs::path& at,std::initializer_list<std::string_view> prefixes,unsigned depth) {
    std::error_code error; std::vector<fs::path> deeper;
    for(fs::directory_iterator entry(at,error),end;!error && entry!=end;entry.increment(error)) {
        std::error_code gone;
        if(entry->is_symlink(gone) || !entry->is_directory(gone)) continue;
        const std::string name=entry->path().filename().string();
        for(const auto prefix:prefixes) if(numbered(name,prefix)) return name;
        deeper.push_back(entry->path());
    }
    if(depth) for(const auto& path:deeper) if(auto found=find_below(path,prefixes,depth-1); !found.empty()) return found;
    return {};
}
// The device's own interfaces ("1-4:1.0"), never a device behind it: a hub's children lie in the same directory.
std::string find_in_interfaces(const fs::path& device,std::initializer_list<std::string_view> prefixes) {
    const std::string own=device.filename().string()+":";
    std::error_code error; std::vector<fs::path> interfaces;
    for(fs::directory_iterator entry(device,error),end;!error && entry!=end;entry.increment(error)) if(entry->path().filename().string().starts_with(own)) interfaces.push_back(entry->path());
    std::sort(interfaces.begin(),interfaces.end());
    for(const auto& path:interfaces) if(auto found=find_below(path,prefixes,3); !found.empty()) return found;
    return {};
}
}
std::vector<GunNode> scan_gun_nodes(const fs::path& usb_devices) {
    std::vector<GunNode> out;
    std::error_code error;
    for(fs::directory_iterator entry(usb_devices,error),end;!error && entry!=end;entry.increment(error)) {
        const std::string name=entry->path().filename().string();
        if(name.find(':')!=std::string::npos) continue;   // an interface
        const auto vendor=number(entry->path()/"idVendor",16),product=number(entry->path()/"idProduct",16);
        if(!vendor || !product || !gun_player(uint16_t(*vendor),uint16_t(*product))) continue;
        const auto bus=number(entry->path()/"busnum",10),address=number(entry->path()/"devnum",10);
        if(!bus || !address) continue;                    // going away just now
        GunNode node; node.device=entry->path(); node.identity=name+"#"+std::to_string(*address);
        node.vendor=uint16_t(*vendor); node.product=uint16_t(*product); node.bus=*bus; node.address=*address;
        std::ifstream file(entry->path()/"descriptors",std::ios::binary);
        const std::vector<char> descriptor{std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
        if(descriptor.size()>=18 && descriptor[0]==18 && descriptor[1]==1) { node.maker_string=uint8_t(descriptor[14]); node.product_string=uint8_t(descriptor[15]); }
        node.hidraw=find_in_interfaces(entry->path(),{"hidraw"});
        out.push_back(std::move(node));
    }
    std::sort(out.begin(),out.end(),[](const GunNode& a,const GunNode& b) { return a.identity<b.identity; });
    return out;
}
std::string gun_serial_port(const fs::path& device) { return find_in_interfaces(device,{"ttyACM","ttyUSB"}); }
bool gun_readable(uint16_t vendor,uint16_t product) {
    for(const auto& node:scan_gun_nodes()) if(node.vendor==vendor && node.product==product && !node.hidraw.empty() && ::access(("/dev/"+node.hidraw).c_str(),R_OK)==0) return true;
    return false;
}
}
