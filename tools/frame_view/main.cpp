// PS Vita: draws ux0:data/frame-view/frame.bin (uc_replay --frames or --stream) with vitaGL and keeps the last frame on the display. Log: log.txt beside it, the picture as raw RGBA: shot.rgba
#include "frame_file.h"
#include "stream_file.h"
#include "vita_gl.h"
#include <vitasdk.h>
#include <vitashark.h>
#include <cstdarg>
#include <cstdlib>
unsigned int _newlib_heap_size_user=224*1024*1024;
extern "C" int __real_shark_init(const char*);
extern "C" int __wrap_shark_init(const char* path) { SceIoStat st; return __real_shark_init(sceIoGetstat("app0:libshacccg.suprx",&st)>=0 ? "app0:libshacccg.suprx" : path); }   // see tools/tev_check
namespace {
void say(const char* f,...) { std::FILE* out=std::fopen("ux0:data/frame-view/log.txt","a"); if(!out) return; va_list a; va_start(a,f); std::vfprintf(out,f,a); va_end(a); std::fclose(out); }
uint64_t now() { return sceKernelGetProcessTimeWide(); }
void clocks() { scePowerSetArmClockFrequency(444); scePowerSetBusClockFrequency(222); scePowerSetGpuClockFrequency(222); scePowerSetGpuXbarClockFrequency(166); }
void shoot() { std::vector<uint8_t> shot(960*544*4); glReadPixels(0,0,960,544,GL_RGBA,GL_UNSIGNED_BYTE,shot.data()); if(std::FILE* out=std::fopen("ux0:data/frame-view/shot.rgba","wb")) { std::fwrite(shot.data(),1,shot.size(),out); std::fclose(out); } }
// A command stream: the reader makes packets as in the game, but on this thread and with the drawing after each. Every other round nothing is drawn. From the fifth round on the reader draws at once, without packets. The first frame of a round decodes everything.
struct StreamView final : gx::CommandSink {
    uc::VitaGl& gl; std::unique_ptr<gx::CommandProcessor> processor; gx::DrawQueue queue; bool drawing=true; uint64_t drawn=0; uint32_t draws=0; std::array<uint32_t,4> source{0,0,640,480};
    explicit StreamView(uc::VitaGl& g) : gl(g) {}
    bool direct=false; bool at_once() const override { return direct; } void draw_now(const gx::CurrentDraw& d) override { ++draws; if(drawing) gl.draw_now(d); }
    void draw(gx::DrawPacket&& d) override { ++draws; queue.push_back(std::move(d)); }
    void send(gx::FramePacket&& p) { p.draws=std::move(queue); queue=gx::DrawQueue{}; if(!drawing) return; const uint64_t start=now(); gl.render(p); if(p.present) gl.show(960,544,source=p.display_source); drawn+=now()-start; last=std::move(p); }
    void copy(const gx::CopyCommand& c) override { if(c.present) return; gx::FramePacket p; p.present=false; p.clear_after_copy=c.clear; p.clear_color=c.clear_color; p.clear_depth=c.clear_depth; p.texture_copy=gx::TextureCopy{c.source,c.target}; send(std::move(p)); if(drawing) finish(); }
    void finish() { const uint64_t start=now(); gl.finish(last); drawn+=now()-start; }
    gx::FramePacket last;
    void run(std::vector<std::byte> file) {
        stream_file::Player player(std::move(file)); constexpr int kRounds=8;
        for(int round=0;round<kRounds;++round) {
            if(!processor) processor=std::make_unique<gx::CommandProcessor>(player.memory(),*this);
            player.start(*processor); drawing=round%2 || round<2; direct=round>=4; int frame=0; uint64_t read=0; drawn=0; draws=0; auto before=processor->stats; std::span<const std::byte> commands; stream_file::End end; bool ends;
            while(player.next(commands,end,ends)) {
                const uint64_t start=now(); processor->run(commands);
                if(ends) { gx::FramePacket p; p.present=end.present; p.clear_after_copy=end.clear; p.black_output=end.black; p.display_source=end.display_source; p.clear_color=processor->clear_color(); p.clear_depth=processor->clear_depth(); send(std::move(p)); }
                read+=now()-start; if(!ends) continue;
                if(end.present) {
                    processor->end_picture(); const uint64_t wait=now(); if(drawing) glFinish(); const uint64_t waited=now()-wait; const auto& s=processor->stats;
                    if(round>=2 && frame) say("round %d%s frame %d: %u draws, reader %.2f ms, drawing %.2f ms, then %.2f ms until the GPU is done; %u bytes, %u lists, %u meshes kept, %u decoded with %u vertices\n",round,direct ? " direct" : "",frame,draws,(read-drawn)/1000.0,drawn/1000.0,waited/1000.0,
                        unsigned(s.bytes-before.bytes),unsigned(s.lists-before.lists),unsigned(s.kept-before.kept),unsigned(s.decoded-before.decoded),unsigned(s.decoded_vertices-before.decoded_vertices));
                    before=s; ++frame; if(drawing) { if(round==kRounds-1) shoot(); vglSwapBuffers(GL_FALSE); } read=0; draws=0; }
                if(drawing) { finish(); if(end.present) { gl.release_unused(); drawn=0; } }
            }
        }
        (void)source;
    }
};
}
int main() {
    sceIoRemove("ux0:data/frame-view/log.txt"); char path[64]="ux0:data/frame-view/frame"; if(std::FILE* name=std::fopen("ux0:data/frame-view/name","r")) { std::fscanf(name,"%15s",path+20); std::fclose(name); } std::strcat(path,".bin");   // the file name says which frame
    std::FILE* file=std::fopen(path,"rb"); if(!file) { say("no %s\nend\n",path); sceKernelExitProcess(1); }
    vglInitExtended(0,960,544,16*1024*1024,SCE_GXM_MULTISAMPLE_NONE); shark_install_log_cb([](const char* m,shark_log_level l,int line) { if(l==SHARK_LOG_ERROR) say("compiler, line %d: %s\n",line,m); });
    static uc::VitaGl gl;
    try {
        char head[8]{}; std::fread(head,1,8,file); std::rewind(file);
        if(!std::memcmp(head,stream_file::kHead,8)) {
            std::fseek(file,0,SEEK_END); std::vector<std::byte> bytes(std::ftell(file)); std::rewind(file); std::fread(bytes.data(),1,bytes.size(),file); gl.initialize(640,480,say); clocks(); say("processor at %d MHz\n",scePowerGetArmClockFrequency()); StreamView view(gl); view.run(std::move(bytes));
            say("shown\nend\n"); for(;;) sceKernelDelayThread(1000000);
        }
        frame_file::Reader reader(file); std::array<uint32_t,4> source{0,0,640,480}; int packets=0; gl.initialize(640,480,say);
        // Several times: an emulator may not have a texture or a program ready the first time. In the last round every packet's frame buffer is shown, with the packet's number
        // as eight squares in the corner (lowest bit on the right), when the file steps is there. With the file separate every draw is a scene of its own (Vita3K, see vita_gl.h).
        SceIoStat st; const bool steps=sceIoGetstat("ux0:data/frame-view/steps",&st)>=0; gl.separate_draws=sceIoGetstat("ux0:data/frame-view/separate",&st)>=0; const int kRounds=steps ? 2 : 6;
        clocks();
        for(int round=0;round<kRounds;++round) {
            // From the third round on the frames are timed: programs and textures are there, and nothing waits for the GPU before the end of a frame.
            reader.again(); packets=0; uint64_t given=0; const bool timed=!steps && round>=2; uint32_t draws=gl.stats().draws; int frame=0;
            for(;;) {
                gx::FramePacket p; if(!reader.next(p)) break; const uint64_t start=now(); gl.render(p); if(!timed) glFinish(); given+=now()-start; if(p.present) source=p.display_source;
                if(steps && round==kRounds-1) {
                    gl.show(960,544,{0,0,640,480}); glEnable(GL_SCISSOR_TEST);
                    for(int bit=0;bit<8;++bit) { const float on=packets>>bit&1; glScissor(960-16*(bit+1),528,16,16); glClearColor(on,on,1,1); glClear(GL_COLOR_BUFFER_BIT); }
                    vglSwapBuffers(GL_FALSE); sceKernelDelayThread(150000);
                } else if(p.present) {
                    const uint64_t show=now(); gl.show(960,544,source); given+=now()-show; const uint64_t wait=now(); if(timed) glFinish(); const uint64_t waited=now()-wait;
                    if(timed) say("round %d frame %d: %u draws, commands %.2f ms, then %.2f ms until the GPU is done\n",round,frame,gl.stats().draws-draws,given/1000.0,waited/1000.0);
                    if(round==kRounds-1) shoot();   // before the clear that ends the frame
                    vglSwapBuffers(GL_FALSE); given=0; ++frame; draws=gl.stats().draws;
                }
                const uint64_t end=now(); gl.finish(p); given+=now()-end; ++packets;
            }
        }
        const auto& s=gl.stats(); say("%d packets, %u draws, %u not drawn, %u programs (%u failed), %u textures, %u copies, %u uses of lost copies, %u draws whose fixed alpha is missing, %u GL errors\n",packets,s.draws,s.skipped,s.programs,s.failed,s.textures,s.copies,s.lost_copies,s.alpha_passes,s.errors);
        say("shown: %u %u %u %u\nend\n",source[0],source[1],source[2],source[3]);
        for(;;) sceKernelDelayThread(1000000);
    } catch(const std::exception& e) { say("%s\nend\n",e.what()); sceKernelExitProcess(1); }
}
