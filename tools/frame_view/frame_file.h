#pragma once
// Whole frame packets in a file, so that two renderers can draw the same frame (uc_replay --frames writes them). Same layout on every little endian machine; a file is
// only for the build that wrote it. Left out: prompts, scene data, texture matrix indices by vertex, pointer data. A file holds the game's own art: never publish one.
#include "gx_packets.h"
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>

namespace frame_file {
constexpr char kHead[8]={'U','C','F','R','A','M','E','3'};
class Writer {
public:
    void open(std::FILE* file) { file_=file; raw(kHead); }
    explicit operator bool() const { return file_; }
    void add(const gx::FramePacket& p) {
        const uint8_t flags=uint8_t(p.present|p.clear_after_copy<<1|p.clear_only<<2|p.black_output<<3|bool(p.texture_copy)<<4);
        value(uint32_t(p.draws.size())); value(flags); value(p.clear_color); value(p.clear_depth); value(p.display_source);
        for(const auto& d:p.draws) {
            value(d.callsite); value(d.primitive); value(d.state->cull); value(d.state->descriptors); optional(d.state->viewport); optional(d.state->scissor);
            if(fresh(d.transforms,transforms_)) { const auto& t=*d.transforms; value(t.projection); value(t.position_rows); value(uint64_t(t.loaded_rows.to_ullong())); value(t.current); value(t.normal_rows); value(uint64_t(t.loaded_normal_rows.to_ullong())); }
            value(d.material); if(fresh(d.uniforms,uniforms_)) value(*d.uniforms); value(d.blend); value(d.texture_wrap); mesh(d);
            texture(d.texture); for(const auto& m:d.texture_maps) texture(m);
        }
        if(p.texture_copy) { value(p.texture_copy->source); texture(p.texture_copy->target); }
    }
private:
    void raw(const char (&s)[8]) { bytes(s,8); }
    void bytes(const void* data,size_t size) { if(size && std::fwrite(data,1,size,file_)!=size) throw std::runtime_error("cannot write the frame file"); }
    template<class T> void value(const T& v) { static_assert(std::is_trivially_copyable_v<T>); bytes(&v,sizeof v); }
    template<class T> void optional(const std::optional<T>& v) { value(uint8_t(v.has_value())); if(v) value(*v); }
    template<class T> void many(std::span<const T> v) { value(uint32_t(v.size())); bytes(v.data(),v.size_bytes()); }
    // Blocks that draws share: a new one has the next number and its data after it. They stay allocated, because their address is their name.
    template<class T> struct Blocks { std::unordered_map<const T*,uint32_t> names; std::vector<gx::Shared<T>> kept; };
    template<class T> bool fresh(const gx::Shared<T>& b,Blocks<T>& blocks) { const auto [at,added]=blocks.names.try_emplace(&*b,uint32_t(blocks.names.size())); value(at->second); if(added) blocks.kept.push_back(b); return added; }
    Blocks<gx::Transforms> transforms_; Blocks<gx::DrawUniform> uniforms_;
    void mesh(const gx::DrawPacket& d) {   // 0: the draw's own
        uint32_t id=0; bool fresh=true; if(d.mesh) { const auto [at,added]=meshes_.try_emplace(d.mesh.get(),uint32_t(meshes_.size()+1)); id=at->second; fresh=added; if(added) kept_meshes_.push_back(d.mesh); }
        value(id); if(fresh) { many(d.vertex_view()); many(d.index_view()); }
    }
    void texture(const std::shared_ptr<const gx::TexturePixels>& t) {
        if(!t) { value(uint32_t(0)); return; }
        const auto [at,fresh]=names_.try_emplace(t.get(),uint32_t(names_.size()+1)); value(at->second); if(!fresh) return;
        t->wait(); kept_.push_back(t); if(t->bc7) throw std::runtime_error("frame files take the game's own textures only");
        value(t->gpu_only); value(t->channels); value(uint32_t(t->levels.size())); for(const auto& l:t->levels) { value(l.width); value(l.height); if(!t->gpu_only) many(std::span<const uint8_t>(l.rgba)); }
    }
    std::FILE* file_=nullptr; std::unordered_map<const gx::TexturePixels*,uint32_t> names_; std::vector<std::shared_ptr<const gx::TexturePixels>> kept_;   // kept: a name is an address
    std::unordered_map<const gx::MeshBuffers*,uint32_t> meshes_; std::vector<std::shared_ptr<const gx::MeshBuffers>> kept_meshes_;
};
class Reader {
public:
    explicit Reader(std::FILE* file) : file_(file) { char head[8]; if(std::fread(head,1,8,file_)!=8 || std::memcmp(head,kHead,8)) throw std::runtime_error("not a frame file"); }
    bool next(gx::FramePacket& p) {
        uint32_t draws; if(std::fread(&draws,1,4,file_)!=4) return false;
        uint8_t flags; value(flags); value(p.clear_color); value(p.clear_depth); value(p.display_source); p.present=flags&1; p.clear_after_copy=flags&2; p.clear_only=flags&4; p.black_output=flags&8;
        for(;draws;--draws) {
            auto& d=p.draws.emplace_back(); auto& s=d.state.edit(); value(d.callsite); value(d.primitive); value(s.cull); value(s.descriptors); optional(s.viewport); optional(s.scissor);
            shared(d.transforms,transforms_,[&](gx::Transforms& t) { uint64_t mask; value(t.projection); value(t.position_rows); value(mask); t.loaded_rows=mask; value(t.current); value(t.normal_rows); value(mask); t.loaded_normal_rows=mask; });
            value(d.material); shared(d.uniforms,uniforms_,[&](gx::DrawUniform& u) { value(u); }); value(d.blend); value(d.texture_wrap); mesh(d); d.texture=texture(); for(auto& m:d.texture_maps) m=texture();
        }
        if(flags&16) { p.texture_copy.emplace(); value(p.texture_copy->source); p.texture_copy->target=texture(); }
        return true;
    }
    void again() { std::fseek(file_,sizeof kHead,SEEK_SET); transforms_.clear(); uniforms_.clear(); }   // from the first packet, with the same textures
private:
    void bytes(void* data,size_t size) { if(size && std::fread(data,1,size,file_)!=size) throw std::runtime_error("the frame file ends early"); }
    template<class T> void value(T& v) { static_assert(std::is_trivially_copyable_v<T>); bytes(&v,sizeof v); }
    template<class T> void optional(std::optional<T>& v) { uint8_t has; value(has); if(has) value(v.emplace()); }
    template<class T> void many(std::vector<T>& v) { uint32_t n; value(n); if(n>(64u<<20)/sizeof(T)) throw std::runtime_error("damaged frame file"); v.resize(n); bytes(v.data(),n*sizeof(T)); }
    template<class T,class Read> void shared(gx::Shared<T>& b,std::vector<gx::Shared<T>>& all,Read read) { uint32_t id; value(id); if(id>all.size()) throw std::runtime_error("damaged frame file"); if(id==all.size()) read(all.emplace_back().edit()); b=all[id]; }
    std::vector<gx::Shared<gx::Transforms>> transforms_; std::vector<gx::Shared<gx::DrawUniform>> uniforms_;
    void mesh(gx::DrawPacket& d) {
        uint32_t id; const long at=std::ftell(file_); value(id); if(!id) { many(d.vertices); many(d.indices); return; }
        if(id<=meshes_.size()) { if(const auto e=data_.find(at); e!=data_.end()) std::fseek(file_,e->second,SEEK_SET); d.mesh=meshes_[id-1]; return; } if(id!=meshes_.size()+1) throw std::runtime_error("damaged frame file");
        auto m=std::make_shared<gx::MeshBuffers>(); many(m->vertices); many(m->indices); data_[at]=std::ftell(file_); d.mesh=meshes_.emplace_back(std::move(m));
    }
    std::shared_ptr<const gx::TexturePixels> texture() {
        uint32_t id; const long at=std::ftell(file_); value(id); if(!id) return {}; if(id<=textures_.size()) { if(const auto d=data_.find(at); d!=data_.end()) std::fseek(file_,d->second,SEEK_SET); return textures_[id-1]; } if(id!=textures_.size()+1) throw std::runtime_error("damaged frame file");
        auto t=std::make_shared<gx::TexturePixels>(); uint32_t n; value(t->gpu_only); value(t->channels); value(n); if(n>15) throw std::runtime_error("damaged frame file"); t->levels.resize(n); for(auto& l:t->levels) { value(l.width); value(l.height); if(!t->gpu_only) many(l.rgba); }
        data_[at]=std::ftell(file_); return textures_.emplace_back(std::move(t));
    }
    std::FILE* file_; std::vector<std::shared_ptr<const gx::TexturePixels>> textures_; std::vector<std::shared_ptr<const gx::MeshBuffers>> meshes_; std::unordered_map<long,long> data_;   // where the data of a texture or mesh ends in the file
};
}
