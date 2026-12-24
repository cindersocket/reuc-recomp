#include "draw.h"
#include "gx_direct.h"
#include "gx_relay.h"
#include "vita_cores.h"
#include "vita_gl.h"
#include <psp2/kernel/processmgr.h>
#include <psp2/io/stat.h>
#include <vitashark.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <vector>

extern "C" int __real_shark_init(const char*);
extern "C" int __wrap_shark_init(const char* path) { SceIoStat st; return __real_shark_init(sceIoGetstat("app0:libshacccg.suprx",&st)>=0 ? "app0:libshacccg.suprx" : path); }
namespace {
void say(const char* format,...) { va_list a; va_start(a,format); std::vfprintf(stderr,format,a); va_end(a); std::fflush(stderr); }
}
namespace {
struct Direct final : uc::GxDirect {
    uc::VitaGl gl; bool ready=false; uint64_t frames=0,since=0,showing=0,copying=0; uc::DrawRelay* relay=nullptr;
    void start() {   // here: on the thread that draws
        if(ready) return; ready=true;
        vglInitExtended(0,960,544,24*1024*1024,SCE_GXM_MULTISAMPLE_NONE); shark_install_log_cb([](const char* m,shark_log_level l,int line) { if(l==SHARK_LOG_ERROR) say("[draw] compiler, line %d: %s\n",line,m); });
        vglWaitVblankStart(GL_FALSE); gl.keep_programs("ux0:data/umbrella/programs.bin"); gl.initialize(640,480,say); since=sceKernelGetProcessTimeWide();
    }
    void shot() {   // UC_SHOTS=<n>: every n-th frame goes to ux0:data/umbrella/shot-<frame>.rgba (960x544, bottom row first), for looking at pictures: those frames take longer
        static const int every=[] { const char* n=std::getenv("UC_SHOTS"); return n ? std::atoi(n) : 0; }(); if(every<=0 || (frames+1)%every) return;
        std::vector<uint8_t> pixels(960*544*4); glReadPixels(0,0,960,544,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data()); char name[64]; std::snprintf(name,sizeof name,"ux0:data/umbrella/shot-%llu.rgba",(unsigned long long)frames+1);
        if(std::FILE* f=std::fopen(name,"wb")) { std::fwrite(pixels.data(),1,pixels.size(),f); std::fclose(f); }
    }
    void draw(const gx::CurrentDraw& d) override { start(); gl.draw_now(d); }
    void sealed(const gx::FramePacket& packet) override {
        start(); struct Time { uint64_t& sum; uint64_t start=sceKernelGetProcessTimeWide(); ~Time() { sum+=sceKernelGetProcessTimeWide()-start; } };
        { const Time time{packet.present ? showing : copying}; seal(packet); } if(!packet.present) return;
        report();
    }
    void seal(const gx::FramePacket& packet) {
        gl.render(packet); if(packet.present) { gl.show(960,544,packet.display_source); shot(); vglSwapBuffers(GL_FALSE); } gl.finish(packet);
    }
    void report() {
        gl.release_unused(); if(++frames%60) return;
        if(relay && relay->timed) { const auto [held,idle]=relay->waited(); say("[draw] ms a frame: reader waits for this thread %.2f, this thread for the reader %.2f, showing a picture %.2f, copies %.2f\n",held/60,idle/60,showing/60000.,copying/60000.); showing=copying=0; }
        const auto& s=gl.stats(); const uint64_t now=sceKernelGetProcessTimeWide(); const double ms=(now-since)/60000.0; since=now;
        say("[draw] frame %llu: %.1f ms a frame, %u draws, %u not drawn, %u programs (%u failed, %u compiled now), %u textures made, %u copies, %u uses of lost copies, %u GL errors, free: video %u KB, main %u KB\n",(unsigned long long)frames,ms,s.draws,s.skipped,
            s.programs,s.failed,s.compiled,s.textures,s.copies,s.lost_copies,s.errors,unsigned(vglMemFree(VGL_MEM_VRAM)/1024),unsigned(vglMemFree(VGL_MEM_RAM)/1024));
    }
};
}
// A thread of its own draws while the reader goes on: on the system's core where a plugin opens it to programs. UC_DRAW_CORE=<0..3>: on that core; -: the reader's thread draws, as without the plugin.
void uc::vita_draw(bool separate) {
    static Direct direct; direct.gl.separate_draws=separate; gx_direct=&direct; const char* text=std::getenv("UC_DRAW_CORE");
    const int core=text ? (text[0]>='0' && text[0]<='3' ? text[0]-'0' : -1) : vita_fourth_core() ? 3 : -1; if(core<0) return;
    static DrawRelay relay(direct,[core] { const int rc=sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(),core==3 ? SCE_KERNEL_CPU_MASK_SYSTEM : vita_core_mask(core)); say("[draw] own thread, core %d, %08X\n",core,unsigned(rc)); });
    relay.timed=std::getenv("UC_GX_READER_TIME")!=nullptr; direct.relay=&relay; gx_direct=&relay;
}
