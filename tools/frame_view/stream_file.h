#pragma once
// The graphics command stream of a few frames in a file, with the guest memory it reads, so that the command processor can be measured alone (uc_replay --stream writes it).
// A file is only for the build that wrote it and holds the game's own art: never publish one.
#include "gx_command.h"
#include "gx_write_watch.h"
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <unordered_map>

namespace stream_file {
constexpr char kHead[8]={'U','C','S','T','R','E','A','2'};
constexpr uint32_t kPage=4096;
struct End { bool present=false,clear=false,black=false; std::array<uint32_t,4> display_source{0,0,640,480}; };
#ifdef UC_GX_TAP
// Beside the game's reader: a second processor reads the same commands from the start, and says which pages the frames need. Those are written before the first job that reads them,
// and again before a job when something marked them since, changed or not, because a mark costs the reader work.
class Writer final : public gx::StreamTap, public gx::CommandSink {
public:
    Writer(std::FILE* file,uint64_t from,uint64_t to) : file_(file),from_(from),to_(to) {}
    void job(std::span<const std::byte> commands,const gx::Memory& memory,const End* end) {
        if(frame_>=to_) return;
        if(!processor_) processor_=std::make_unique<gx::CommandProcessor>(memory,*this);
        const bool wanted=frame_>=from_; if(wanted && !open_) { open_=true; bytes(kHead,8); processor_->forget(); processor_->registers([&](auto& v) { bytes(&v,sizeof v); }); copies(); }
        std::vector<gx::Memory::Read> read; const uint32_t stamp=gx::watch_stamp(); if(wanted) gx::Memory::log=&read;
        size_t used=0; try { used=processor_->run(commands); } catch(...) { gx::Memory::log=nullptr; throw; } gx::Memory::log=nullptr; if(!wanted) { if(end) frame_+=end->present; return; }
        for(const auto& r:read) for(uint64_t p=r.address&~(kPage-1);p<uint64_t(r.address)+r.size;p+=kPage) { const uint32_t page=(p&0x3FFFFFFF)/kPage; if(const auto [at,fresh]=pages_.try_emplace(page,Page{uint32_t(p),stamp}); fresh) put(at->second,memory); }
        for(auto& [page,p]:pages_) if(p.stamp!=stamp && gx::written_since(p.address,kPage,p.stamp)) { p.stamp=stamp; put(p,memory); }
        tag('C'); value(uint32_t(used)); bytes(commands.data(),used);
        if(end) { tag('E'); value(end->present); value(end->clear); value(end->black); value(end->display_source); if((frame_+=end->present)==to_) { tag('.'); uint32_t top[2]{}; for(const auto& [page,p]:pages_) if(page<0x20000) { auto& t=top[page>>16]; t=std::max(t,((page&0xFFFF)+1)*kPage); } for(const uint32_t t:top) value(t); std::fflush(file_); } }
    }
    void job(std::span<const std::byte> commands,const gx::Memory& memory,bool ends,bool present,bool clear,bool black,const std::array<uint32_t,4>& source) override { const End end{present,clear,black,source}; job(commands,memory,ends ? &end : nullptr); }
private:
    struct Page { uint32_t address,stamp; };
    void draw(gx::DrawPacket&&) override {}
    void copy(const gx::CopyCommand&) override {}
    void put(const Page& p,const gx::Memory& memory) { tag('P'); value(p.address); const auto data=memory.read(p.address,kPage); bytes(data.data(),kPage); }
    void copies() { const auto& all=processor_->copies(); value(uint32_t(all.size())); for(const auto& [address,pixels]:all) { value(address); value(pixels->channels); value(pixels->levels[0].width); value(pixels->levels[0].height); } }
    void tag(char c) { value(c); }
    template<class T> void value(const T& v) { bytes(&v,sizeof v); }
    void bytes(const void* data,size_t size) { if(size && std::fwrite(data,1,size,file_)!=size) throw std::runtime_error("cannot write the stream file"); }
    std::FILE* file_; uint64_t from_,to_,frame_=0; bool open_=false; std::unique_ptr<gx::CommandProcessor> processor_; std::unordered_map<uint32_t,Page> pages_;
};
#endif
// Plays a file that is in memory whole. next() writes the pages of the next job to guest memory and gives its commands; the caller runs them.
class Player {
public:
    Player(std::vector<std::byte> file) : file_(std::move(file)),locked_(16<<10) {
        char head[8]; bytes(head,8); uint32_t top[2]; if(std::memcmp(head,kHead,8)) throw std::runtime_error("not a stream file of this build");
        at_=file_.size()-sizeof top; for(auto& t:top) value(t); mem1_.resize(top[0]); mem2_.resize(top[1]);   // no more guest memory than the frames read
    }
    gx::Memory memory() const { return {mem1_,mem2_,locked_}; }
    void start(gx::CommandProcessor& processor) {
        at_=8; processor.forget(); processor.registers([&](auto& v) { bytes(&v,sizeof v); }); processor.restored(); uint32_t n; value(n);
        for(;n;--n) { uint32_t address,width,height; auto p=std::make_shared<gx::TexturePixels>(); value(address); value(p->channels); value(width); value(height); p->gpu_only=true; p->guest_address=address; p->levels.push_back({width,height,{}}); processor.set_copy(address,std::move(p)); }
    }
    bool next(std::span<const std::byte>& commands,End& end,bool& ends) {   // false: the file is through
        ends=false; for(;;) {
            char tag; value(tag); if(tag=='.') return false;
            if(tag=='P') { uint32_t address; value(address); bytes(const_cast<std::byte*>(memory().read(address,kPage).data()),kPage); gx::note_device_write(address,kPage); }
            else if(tag=='C') { uint32_t size; value(size); if(size>file_.size()-at_) throw std::runtime_error("damaged stream file"); commands=std::span(file_).subspan(at_,size); at_+=size;
                if(at_<file_.size() && file_[at_]==std::byte('E')) { ++at_; value(end.present); value(end.clear); value(end.black); value(end.display_source); ends=true; } return true; }
            else throw std::runtime_error("damaged stream file");
        }
    }
    size_t place() const { return at_; }   // between jobs, to play some of them again with the memory they need
    void go(size_t place) { at_=place; }
private:
    template<class T> void value(T& v) { bytes(&v,sizeof v); }
    void bytes(void* to,size_t size) { if(size>file_.size()-at_) throw std::runtime_error("damaged stream file"); std::memcpy(to,file_.data()+at_,size); at_+=size; }
    std::vector<std::byte> file_; size_t at_=0; std::vector<std::byte> mem1_,mem2_,locked_;
};
}
