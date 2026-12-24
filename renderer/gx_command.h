#pragma once
#include "front_map.h"
#include "gx_clip.h"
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
// The next draw as the processor has it, for a sink that draws at once: nothing is copied, and nothing outlives the call. A version changes when its part may have changed.
struct CurrentDraw {
    struct Versions { uintptr_t state = 1, projection = 1, rows = 1, normals = 1, lights = 1, coords = 1, registers = 1, few = 1, program = 1, textures = 1; };   // lights: with the material colors; few: pixel, fog, indirect; program: what else chooses the shaders, and blend
    uint8_t primitive; const std::shared_ptr<const MeshBuffers>& mesh; const State& state; const Transforms& transforms; const DrawUniform& uniforms; const TevMaterial& material; const BlendState& blend;
    std::array<const std::shared_ptr<const TexturePixels>*, 8> textures; const std::array<uint8_t, 8>& wrap; const std::shared_ptr<const TextureBank>& bank; Versions versions;
};
struct CommandSink {
    virtual ~CommandSink() = default;
    virtual bool at_once() const { return false; }   // true: draw_now() instead of draw()
    virtual void draw_now(const CurrentDraw&) {}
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
    size_t run(std::span<const std::byte> commands) { stats.bytes += commands.size(); return walk(commands, nullptr); }   // how much it read: a command that is not all there yet is left for the next call
    // The colour and depth a clearing copy leaves behind.
    std::array<uint8_t, 4> clear_color() const { return {uint8_t(bp_[0x4F]), uint8_t(bp_[0x50] >> 8), uint8_t(bp_[0x50]), uint8_t(bp_[0x4F] >> 8)}; }
    uint32_t clear_depth() const { return bp_[0x51] & 0xFFFFFF; }
    // For a file of commands: every register, in and out. restored() makes the blocks of the next draw from them again.
    template<class F> void registers(F&& each) { each(cp_); each(bp_); each(xf_); each(mask_); each(*reinterpret_cast<std::array<std::byte, 1u << 20>*>(tmem_.data())); auto& u = uniforms_.edit(); each(u.registers); each(u.konst); auto& t = transforms_.edit(); each(t.loaded_rows); each(t.loaded_normal_rows); }
    void restored();
    void end_picture();   // after the commands of each picture: the lists nobody has called for 256 of them go. The game does not show a picture with a command, so its end has to be told
    size_t kept_lists() const { return lists_.size(); }
    void forget() { lists_.clear(); bound_.clear(); palettes_.clear(); loaded_.fill({}); cache_.clear(); textures_dirty_ = true; }   // decode everything again
    const auto& copies() const { return copies_; }
    void set_copy(uint32_t address, std::shared_ptr<const TexturePixels> pixels) { copies_[address] = std::move(pixels); copy_marks_ |= copy_mark(address); }
    struct Stats { uint64_t draws = 0, vertices = 0, lists = 0, bytes = 0, kept = 0, decoded = 0, passed = 0, decoded_vertices = 0, stale = 0, outside = 0; } stats;   // passed: lists read without keeping them; outside: draws left out, they are not in the others
private:
    struct List;
    size_t walk(std::span<const std::byte> bytes, List* list, size_t from = 0);
    void cp(uint32_t reg, uint32_t value);
    template<bool Swap> void xf(uint32_t address, uint32_t count, const void* words);   // Swap: as they are in guest memory
    void indexed(uint32_t head, uint32_t array);
    void bp(uint32_t word);
    void bp_changed(uint32_t reg);
    void color(uint32_t reg, bool konst, float low, float high);
    // Consecutive primitives of one vertex format, drawn as one mesh. In a display list the mesh is kept until the list, its arrays or their layout change.
    struct LayoutKey { std::array<uint32_t, 5> formats{}; uint32_t used = 0; std::array<uint32_t, 12> address{}; std::array<uint8_t, 12> stride{}; };   // the CP registers a layout is made of; used: a bit for each array that is read
    struct Run { size_t begin = 0, end = 0; uint8_t op = 0; LayoutKey key; std::shared_ptr<const MeshBuffers> mesh; std::vector<Vertices::SourceRange> sources; uint32_t stamp = 0; ClipBox box; };
    // The commands of a list, read once: no padding, no write that repeats the one before it to the same register, values in the machine's byte order.
    struct Op { enum Kind : uint8_t { bp, color, special, cp, xf, indexed, run } kind; uint8_t reg = 0; uint16_t count = 0; uint32_t value = 0, more = 0; };   // more: the mask of bp, where the values of color and xf are in `words`
    struct List { uint32_t used = 0; uint32_t address = 0, size = 0, stamp = 0; bool parsed = false; uint8_t changes = 0; std::vector<std::byte> bytes; std::vector<Op> ops; std::vector<uint32_t> words; std::vector<Run> runs; };   // changes: calls in a row that found another content
    void replay(std::span<const std::byte> bytes, List& list);
    void record(List& list, Op op, std::array<uint32_t, 256>& last);
    LayoutKey layout_key(uint8_t vat, const VertexLayout& layout) const;
    bool same_layout(const LayoutKey& key, uint8_t vat) const;
    bool draw_kept(Run& run, const List& list, std::span<const std::byte> bytes);
    std::pair<std::shared_ptr<MeshBuffers>, size_t> decode_run(std::span<const std::byte> bytes, size_t at, const VertexLayout& format, bool whole, MeshSources* sources) const;
    size_t run(std::span<const std::byte> bytes, size_t at, List* list);   // draws the run that starts at `at`; where it ends
    void draw(uint8_t primitive, uint8_t vat, std::shared_ptr<const MeshBuffers> mesh);
    const VertexLayout& layout(uint8_t vat);
    void refresh();
    void refresh_projection();
    bool outside(const Run& run);
    void refresh_state();
    void refresh_stages();
    void refresh_uniforms();
    void refresh_lights();
    void bind_textures();
    void copy();
    float value(uint32_t address) const;

    Memory memory_;
    CommandSink& sink_;
    CurrentDraw::Versions versions_;
    std::array<uint32_t, 256> cp_{}, bp_{};
    std::array<uint32_t, 0x1058> xf_{};
    uint32_t mask_ = 0xFFFFFF;
    std::vector<std::byte> tmem_;
    uint32_t watch_resets_ = 0;
    using Versions = CurrentDraw::Versions; struct Verified; std::shared_ptr<Verified> verified_; void verify_versions();
    bool in_list_ = false;   // in a list that is read without keeping it
    int clip_ = -1;   // UC_GX_CLIP: 0 draw everything, 1 leave out kept meshes outside the picture (the default for a sink that draws at once), 2 only check that they are; -1: not asked yet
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
    uint32_t frame_ = 0;   // pictures ended
    FrontMap<uint32_t, List, 11> lists_;   // by guest address
    TextureCache cache_;
    // What bind_textures found for these registers. The cache itself looks at the bytes of texture and palette; here it is enough that nobody has written them.
    struct Palette { uint32_t stamp = 0, id = 0; std::vector<std::byte> bytes; };   // by address and size in memory: the same id means the same colors
    struct Loaded { uint32_t id = 0, size = 0; };   // what was loaded at each 512 bytes of texture memory: the palette's id with the place in it, and how much of it follows; 0: not known
    struct Bound { uint32_t image, levels, format, palette; TextureCache::Handle handle; };
    std::unordered_map<uint64_t, Palette> palettes_; uint32_t palette_ids_ = 0; std::array<Loaded, 2048> loaded_{};
    FrontMap<uint32_t, std::vector<Bound>, 8> bound_; uint64_t bound_version_ = 0;
    void load_palette(uint32_t address, size_t offset, size_t size);
    std::shared_ptr<const TexturePixels> texture(uint32_t bank, uint32_t image, uint32_t mode, uint32_t address);
    uint64_t texture_rows_ = ~uint64_t(0);   // the matrix rows that tex_rows is made from
    std::unordered_map<uint32_t, std::shared_ptr<const TexturePixels>> copies_;   // by physical address
    uint64_t copy_marks_ = 0; static uint64_t copy_mark(uint32_t address) { return uint64_t(1) << ((address * 0x9E3779B1u) >> 26); }   // most textures are no copies: a look at one bit says so
};
}
