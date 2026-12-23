// Draws a frame file with the desktop renderer: frame_view <file> <picture.png> [folder for the frame buffer after each packet]. The reference for a new renderer.
#include "frame_file.h"
#include "vulkan_renderer.h"
#include <set>
int main(int argc,char** argv) {
    if(argc!=3 && argc!=4) { std::fprintf(stderr,"usage: frame_view <frame file> <picture.png> [folder]\n"); return 2; }
    SDL_Window* window=nullptr; int result=0;
    try {
        std::unique_ptr<std::FILE,int(*)(std::FILE*)> file(std::fopen(argv[1],"rb"),std::fclose); if(!file) throw std::runtime_error("cannot open the frame file");
        if(!SDL_Init(SDL_INIT_VIDEO) || !(window=SDL_CreateWindow("frame_view",640,480,SDL_WINDOW_VULKAN|SDL_WINDOW_HIDDEN))) throw std::runtime_error(SDL_GetError());
        uc::VulkanRenderer renderer; renderer.initialize(window,false,std::filesystem::path(SDL_GetBasePath())/"data/shaders",0.5,16.0/9);   // a frame buffer of 640x480, the game's own size; it shows 360 of the lines
        frame_file::Reader reader(file.get()); std::set<const gx::TexturePixels*> known; uint64_t serial=0; size_t draws=0,packets=0; uc::RenderPixels pixels;
        for(;;) {
            gx::FramePacket p; if(!reader.next(p)) break; p.serial=++serial; draws+=p.draws.size(); std::vector<const gx::TexturePixels*> lost;
            for(const auto& d:p.draws) for(int m=0;m<8;++m) if(const auto& t=m ? d.texture_maps[m-1] : d.texture; t && t->gpu_only && known.insert(t.get()).second) lost.push_back(t.get());   // copied before the file starts
            if(!lost.empty()) { std::fprintf(stderr,"%zu picture copies are older than the file: drawn empty\n",lost.size()); renderer.lost_copies(lost); }
            const bool present=p.present,clear=p.clear_after_copy; if(p.texture_copy) known.insert(p.texture_copy->target.get()); p.clear_after_copy=false;   // cleared on its own below: the picture is read first
            const auto run=[&](const gx::FramePacket& packet) { while(!renderer.render(packet)) renderer.wait_for_pending(1000000000); while(renderer.wait_for_pending(1000000000)) renderer.poll_completions(); };
            run(p); if(present || argc==4) { auto now=renderer.capture(p.serial,true); if(argc==4) { auto solid=now; for(size_t i=3;i<solid.rgba.size();i+=4) solid.rgba[i]=255; uc::save_png(solid,std::filesystem::path(argv[3])/(std::to_string(packets)+".png")); } if(present) pixels=std::move(now); }
            if(clear) { gx::FramePacket c; c.serial=++serial; c.present=false; c.clear_only=true; c.clear_color=p.clear_color; c.clear_depth=p.clear_depth; c.display_source=p.texture_copy ? p.texture_copy->source : p.display_source; run(c); }
            ++packets;
        }
        if(pixels.rgba.empty()) throw std::runtime_error("no finished frame in the file"); for(size_t i=3;i<pixels.rgba.size();i+=4) pixels.rgba[i]=255;
        uc::save_png(pixels,argv[2]); std::printf("%zu packets, %zu draws, %ux%u\n",packets,draws,pixels.width,pixels.height);
    } catch(const std::exception& e) { std::fprintf(stderr,"frame_view: %s\n",e.what()); result=1; }
    if(window) SDL_DestroyWindow(window); SDL_Quit(); return result;
}
