#pragma once
#include "gx_vertices.h"
#include <unordered_map>

namespace gx {
// A copy out of the picture: BP register 0x52, with the registers it reads.
struct CopyCommand {
    bool present = false, clear = false;
    std::array<uint32_t, 4> source{};      // x, y, width, height
    std::array<uint8_t, 4> clear_color{};
    uint32_t clear_depth = 0, address = 0; // guest address of the texture or of the display buffer
    std::shared_ptr<const TexturePixels> target;   // a texture copy: what later draws sample
};
struct CommandSink {
    virtual ~CommandSink() = default;
    virtual void draw(DrawPacket&&) = 0;
    virtual void copy(const CopyCommand&) = 0;
};
#ifdef UC_GX_TAP
struct StreamTap {   // sees each piece of the stream before the reader does; `ends`: a batch ends after it
    virtual ~StreamTap() = default;
    virtual void job(std::span<const std::byte> commands, const Memory& memory, bool ends, bool present, bool clear, bool black, const std::array<uint32_t, 4>& display_source) = 0;
};
inline StreamTap* stream_tap = nullptr;
#endif
// Reads the graphics chip's command stream (CP, XF and BP registers, matrices, display lists, vertices) and gives the draws it stands for. It knows nothing of the
// game or of its graphics library: its only inputs are the bytes and the guest memory they point to, so it can run on another core, as the chip does.
class CommandProcessor {
public:
    CommandProcessor(Memory memory, CommandSink& sink);
    size_t run(std::span<const std::byte> commands) { return walk(commands, nullptr); }   // how much it read: a command that is not all there yet is left for the next call
    // The colour and depth a clearing copy leaves behind.
    std::array<uint8_t, 4> clear_color() const { return {uint8_t(bp_[0x4F]), uint8_t(bp_[0x50] >> 8), uint8_t(bp_[0x50]), uint8_t(bp_[0x4F] >> 8)}; }
    uint32_t clear_depth() const { return bp_[0x51] & 0xFFFFFF; }
    // For a file of commands: every register, in and out. restored() makes the blocks of the next draw from them again.
    template<class F> void registers(F&& each) { each(cp_); each(bp_); each(xf_); each(mask_); each(*reinterpret_cast<std::array<std::byte, 1u << 20>*>(tmem_.data())); auto& u = uniforms_.edit(); each(u.registers); each(u.konst); auto& t = transforms_.edit(); each(t.loaded_rows); each(t.loaded_normal_rows); }
    void restored();
    void forget() { lists_.clear(); cache_.clear(); textures_dirty_ = true; }   // decode everything again
    const auto& copies() const { return copies_; }
    void set_copy(uint32_t address, std::shared_ptr<const TexturePixels> pixels) { copies_[address] = std::move(pixels); }
    struct Stats { uint64_t draws = 0, vertices = 0, lists = 0, bytes = 0, kept = 0, decoded = 0, decoded_vertices = 0, stale = 0; } stats;
private:
    struct List;
    size_t walk(std::span<const std::byte> bytes, List* list);
    void cp(uint32_t reg, uint32_t value);
    void xf(uint32_t address, const std::byte* words, uint32_t count);
    void bp(uint32_t word);
    // Consecutive primitives of one vertex format, drawn as one mesh. In a display list the mesh is kept until the list, its arrays or their layout change.
    struct Run { size_t begin = 0, end = 0; VertexLayout layout; std::shared_ptr<const MeshBuffers> mesh; std::vector<Vertices::SourceRange> sources; uint32_t stamp = 0; };
    struct List { uint32_t address = 0, size = 0, stamp = 0; std::vector<Run> runs; };
    std::pair<std::shared_ptr<MeshBuffers>, size_t> decode_run(std::span<const std::byte> bytes, size_t at, const VertexLayout& format, bool whole, MeshSources* sources) const;
    size_t run(std::span<const std::byte> bytes, size_t at, List* list);   // draws the run that starts at `at`; where it ends
    void draw(uint8_t primitive, uint8_t vat, std::shared_ptr<const MeshBuffers> mesh);
    const VertexLayout& layout(uint8_t vat);
    void refresh();
    void refresh_state();
    void refresh_stages();
    void refresh_uniforms();
    void refresh_lights();
    void bind_textures();
    void copy();
    float value(uint32_t address) const;

    Memory memory_;
    CommandSink& sink_;
    std::array<uint32_t, 256> cp_{}, bp_{};
    std::array<uint32_t, 0x1058> xf_{};
    uint32_t mask_ = 0xFFFFFF;
    std::vector<std::byte> tmem_;
    uint32_t watch_resets_ = 0;
    bool verify_;   // UC_GX_CACHE_VERIFY=1: decode what is kept again and report differences
    // What the next draw carries. Draws share each block until a register it is made from changes.
    Shared<State> state_;
    Shared<Transforms> transforms_;
    Shared<DrawUniform> uniforms_;
    TevMaterial material_;
    BlendState blend_;
    std::shared_ptr<const TextureBank> bank_;
    std::array<std::shared_ptr<const TexturePixels>, 8> textures_;
    std::array<uint8_t, 8> wrap_{};
    std::array<VertexLayout, 8> layouts_;
    uint8_t layouts_known_ = 0;
    uint8_t formats_dirty_ = 0xFF, lights_dirty_ = 0xFF;   // by vertex format, by light
    uint64_t rows_written_ = 0; uint32_t normal_rows_written_ = 0;   // matrix rows that hold what xf_ has: before the first write they are GX's start values
    bool state_dirty_ = true, stages_dirty_ = true, uniforms_dirty_ = true, matrices_dirty_ = true, projection_dirty_ = true, textures_dirty_ = true, bank_dirty_ = true;
    std::unordered_map<uint32_t, List> lists_;   // by guest address
    TextureCache cache_;
    std::unordered_map<uint32_t, std::shared_ptr<const TexturePixels>> copies_;   // by physical address
};
}
