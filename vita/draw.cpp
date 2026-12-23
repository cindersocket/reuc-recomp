#include "draw.h"
#include "vita_gl.h"
#include <psp2/io/stat.h>
#include <vitashark.h>
#include <cstdarg>
#include <cstdio>

extern "C" int __real_shark_init(const char*);
extern "C" int __wrap_shark_init(const char* path) { SceIoStat st; return __real_shark_init(sceIoGetstat("app0:libshacccg.suprx",&st)>=0 ? "app0:libshacccg.suprx" : path); }
namespace {
void say(const char* format,...) { va_list a; va_start(a,format); std::vfprintf(stderr,format,a); va_end(a); std::fflush(stderr); }
}
void uc::vita_draw(const gx::FramePacket& packet,bool separate) {
    static VitaGl gl; static uint64_t frames=0;
    static const bool ready=[&] {   // here: vitaGL wants one thread for everything
        vglInitExtended(0,960,544,24*1024*1024,SCE_GXM_MULTISAMPLE_NONE); shark_install_log_cb([](const char* m,shark_log_level l,int line) { if(l==SHARK_LOG_ERROR) say("[draw] compiler, line %d: %s\n",line,m); });
        gl.separate_draws=separate; gl.initialize(640,480,say); return true; }();
    (void)ready; gl.render(packet);
    if(packet.present) {
        gl.show(960,544,packet.display_source); vglSwapBuffers(GL_FALSE);
        if(++frames%60==0) { const auto& s=gl.stats(); say("[draw] frame %llu: %u draws, %u not drawn, %u programs (%u failed), %u textures made, %u copies, %u uses of lost copies, %u GL errors, free: video %u KB, main %u KB\n",(unsigned long long)frames,s.draws,s.skipped,
            s.programs,s.failed,s.textures,s.copies,s.lost_copies,s.errors,unsigned(vglMemFree(VGL_MEM_VRAM)/1024),unsigned(vglMemFree(VGL_MEM_RAM)/1024)); }
    }
    gl.finish(packet); if(packet.present) gl.release_unused();
}
