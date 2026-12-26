// Lists the light guns and what they report, and writes the same to ux0:data/lightgun.log. For trying guns, hubs and the driver; no game.
//   TRIANGLE: controller mode for all guns (ZJ)   CIRCLE: one kick each (ZS, Z5, ZX)   START: end
#include "../light_gun.h"
#include "lightgun_usb.h"
#include <psp2/appmgr.h>
#include <psp2/ctrl.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/vshbridge.h>
#include <taihen.h>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <string>
#include "debugScreen.h"
namespace {
SceUID file=-1;
void say(const char* format,...) {
    char line[256]; va_list list; va_start(list,format); const int n=std::vsnprintf(line,sizeof line,format,list); va_end(list);
    psvDebugScreenPrintf("%s",line); if(file>=0 && n>0) { sceIoWrite(file,line,SceSize(n)); sceIoSyncByFd(file,0); }
}
struct Seen { uint16_t product=0; unsigned reports=0; std::string last; };
}
int main() {
    psvDebugScreenInit();
    int found[2]{};
    if(_vshKernelSearchModuleByName("lightgun",found)<0) {   // the calls of the driver are bound when a program starts: load it, then start again
        file=sceIoOpen("ux0:data/lightgun.log",SCE_O_WRONLY|SCE_O_CREAT|SCE_O_TRUNC,0666);
        const SceUID module=taiLoadStartKernelModule("ux0:data/lightgun.skprx",0,nullptr,0);
        say("driver: %08X\n",unsigned(module));
        if(module<0) { say("ux0:data/lightgun.skprx could not be loaded. The program ends in 10 seconds.\n"); sceKernelDelayThread(10000000); return 0; }
        if(file>=0) sceIoClose(file);
        sceAppMgrLoadExec("app0:eboot.bin",nullptr,nullptr); return 0;
    }
    file=sceIoOpen("ux0:data/lightgun.log",SCE_O_WRONLY|SCE_O_CREAT|SCE_O_APPEND,0666);
    say("open: %08X\nTRIANGLE controller mode, CIRCLE kick, START end\n",unsigned(lightgunUsbOpen()));
    std::map<uint32_t,Seen> guns; SceCtrlData pad{},before{}; uint64_t next=sceKernelGetProcessTimeWide()+1000000;
    for(;;) {
        LightgunEvent e[32]; const int n=lightgunUsbRead(e,32,20000);
        for(int i=0;i<n;++i) {
            if(e[i].kind==LIGHTGUN_ARRIVED) {
                guns[e[i].gun].product=e[i].product; say("gun %u: player %u, place",unsigned(e[i].gun),e[i].product-lightgun::kGunFirstProduct+1);
                for(const auto b:e[i].data) say(" %02X",b);
                say("\n");
            } else if(e[i].kind==LIGHTGUN_LEFT) { say("gun %u: gone\n",unsigned(e[i].gun)); guns.erase(e[i].gun); }
            else {
                auto& g=guns[e[i].gun]; ++g.reports; char text[64]; int at=0;
                for(int k=0;k<e[i].size;++k) at+=std::snprintf(text+at,sizeof text-size_t(at),"%02X ",e[i].data[k]);
                if(const auto r=lightgun::parse_gun_report({e[i].data,e[i].size})) std::snprintf(text+at,sizeof text-size_t(at),"%.3f %.3f %02X",double(r->x),double(r->y),unsigned(r->buttons));
                g.last=text;
            }
        }
        before=pad; sceCtrlPeekBufferPositive(0,&pad,1); const unsigned pressed=pad.buttons&~before.buttons;
        if(pressed&SCE_CTRL_START) break;
        const auto tell=[&](const char* text) { for(const auto& [id,g]:guns) say("gun %u: %s %d\n",unsigned(id),text,lightgunUsbCommand(id,text)); sceKernelDelayThread(100000); };   // the guns need 83 ms between two commands
        if(pressed&SCE_CTRL_TRIANGLE) tell("ZJ");
        if(pressed&SCE_CTRL_CIRCLE) { tell("ZS"); tell("Z5"); tell("ZX"); }
        if(const uint64_t now=sceKernelGetProcessTimeWide();now>=next) {
            next=now+1000000; sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
            for(auto& [id,g]:guns) if(g.reports) { say("gun %u: %u reports, %s\n",unsigned(id),g.reports,g.last.c_str()); g.reports=0; }
        }
    }
    return 0;
}
