#include "light_gun_transport.h"
#include "light_gun.h"
#include "vita/lightgun_usb.h"
#include <psp2/kernel/threadmgr.h>
#include <array>
#include <cstdio>
#include <string>
// Vita and Vita TV: the guns through the kernel plugin in vita/. The program loads the plugin first (vita/README.md): these calls are not there without it.
namespace lightgun {
namespace {
class VitaGuns final : public GunTransport {
public:
    void poll(std::vector<GunEvent>& out,unsigned timeout_ms) override {
        std::array<LightgunEvent,32> got;
        const int n=lightgunUsbRead(got.data(),int(got.size()),timeout_ms*1000);
        if(n<0) sceKernelDelayThread(timeout_ms*1000);
        for(int i=0;i<n;++i) {
            const auto& from=got[i]; GunEvent e; e.id=from.gun;
            if(from.kind==LIGHTGUN_REPORT) e.report.assign(from.data,from.data+from.size);
            else {
                e.kind=from.kind==LIGHTGUN_ARRIVED ? GunEvent::Kind::arrived : GunEvent::Kind::left; e.vendor=kGunVendor; e.product=from.product;
                std::fprintf(stderr,"[lightgun] RS3 gun %s: player %u\n",from.kind==LIGHTGUN_ARRIVED ? "found" : "gone",unsigned(from.product-kGunFirstProduct+1));
            }
            out.push_back(std::move(e));
        }
    }
    bool command(uint64_t id,std::string_view text) override { return lightgunUsbCommand(uint32_t(id),std::string(text).c_str())>=0; }
    bool calibrate(uint64_t id,const std::vector<GunRead>& reads) override {
        for(const auto read:reads) {
            if(lightgunUsbString(uint32_t(id),read==GunRead::set,kGunStringLanguage)<0) return false;   // never again: a repeat would count twice
            sceKernelDelayThread(kGunReadGapMs*1000);
        }
        return true;
    }
};
}
std::unique_ptr<GunTransport> open_gun_transport() { return lightgunUsbOpen()<0 ? nullptr : std::make_unique<VitaGuns>(); }
}
