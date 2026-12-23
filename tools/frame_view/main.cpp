// PS Vita: draws ux0:data/frame-view/frame.bin (uc_replay --frames) with vitaGL and keeps the last frame on the display. Log: ux0:data/frame-view/log.txt
#include "frame_file.h"
#include "vita_gl.h"
#include <vitasdk.h>
#include <vitashark.h>
#include <cstdarg>
#include <cstdlib>
unsigned int _newlib_heap_size_user=160*1024*1024;
extern "C" int __real_shark_init(const char*);
extern "C" int __wrap_shark_init(const char* path) { SceIoStat st; return __real_shark_init(sceIoGetstat("app0:libshacccg.suprx",&st)>=0 ? "app0:libshacccg.suprx" : path); }   // see tools/tev_check
namespace {
void say(const char* f,...) { std::FILE* out=std::fopen("ux0:data/frame-view/log.txt","a"); if(!out) return; va_list a; va_start(a,f); std::vfprintf(out,f,a); va_end(a); std::fclose(out); }
}
int main() {
    sceIoRemove("ux0:data/frame-view/log.txt"); std::FILE* file=std::fopen("ux0:data/frame-view/frame.bin","rb"); if(!file) { say("no frame.bin\nend\n"); sceKernelExitProcess(1); }
    vglInitExtended(0,960,544,16*1024*1024,SCE_GXM_MULTISAMPLE_NONE); shark_install_log_cb([](const char* m,shark_log_level l,int line) { if(l==SHARK_LOG_ERROR) say("compiler, line %d: %s\n",line,m); });
    static uc::VitaGl gl;
    try {
        frame_file::Reader reader(file); std::array<uint32_t,4> source{0,0,640,480}; int packets=0; gl.initialize(640,480,say);
        // Several times: an emulator may not have a texture or a program ready the first time. In the last round every packet's frame buffer is shown, with the packet's number
        // as eight squares in the corner (lowest bit on the right), when the file steps is there. With the file separate every draw is a scene of its own (Vita3K, see vita_gl.h).
        SceIoStat st; const bool steps=sceIoGetstat("ux0:data/frame-view/steps",&st)>=0; gl.separate_draws=sceIoGetstat("ux0:data/frame-view/separate",&st)>=0; constexpr int kRounds=2;
        for(int round=0;round<kRounds;++round) {
            reader.again(); packets=0;
            for(;;) {
                gx::FramePacket p; if(!reader.next(p)) break; gl.render(p); glFinish(); if(p.present) source=p.display_source;
                if(steps && round==kRounds-1) {
                    gl.show(960,544,{0,0,640,480}); glEnable(GL_SCISSOR_TEST);
                    for(int bit=0;bit<8;++bit) { const float on=packets>>bit&1; glScissor(960-16*(bit+1),528,16,16); glClearColor(on,on,1,1); glClear(GL_COLOR_BUFFER_BIT); }
                    vglSwapBuffers(GL_FALSE); sceKernelDelayThread(150000);
                } else if(p.present) { gl.show(960,544,source); vglSwapBuffers(GL_FALSE); }
                gl.finish(p); ++packets;
            }
        }
        const auto& s=gl.stats(); say("%d packets, %u draws, %u not drawn, %u programs (%u failed), %u textures, %u copies, %u uses of lost copies, %u draws whose fixed alpha is missing, %u GL errors\n",packets,s.draws,s.skipped,s.programs,s.failed,s.textures,s.copies,s.lost_copies,s.alpha_passes,s.errors);
        say("shown: %u %u %u %u\nend\n",source[0],source[1],source[2],source[3]);
        for(;;) sceKernelDelayThread(1000000);
    } catch(const std::exception& e) { say("%s\nend\n",e.what()); sceKernelExitProcess(1); }
}
