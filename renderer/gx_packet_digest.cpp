#include "gx_packet_digest.h"
#include <bit>

namespace gx {
namespace {
constexpr uint64_t kSeed = 0x9E3779B97F4A7C15ull;
uint64_t mix(uint64_t h, uint64_t v) { h ^= v; h *= 0xBF58476D1CE4E5B9ull; return h ^ (h >> 29); }
uint64_t mix_bytes(uint64_t h, const uint8_t* bytes, size_t size) {
    h = mix(h, size);
    for (; size >= 8; bytes += 8, size -= 8) { uint64_t v; std::memcpy(&v, bytes, 8); h = mix(h, v); }
    uint64_t rest = 0;
    if (size) std::memcpy(&rest, bytes, size);
    return mix(h, rest);
}
uint32_t packed(const std::array<uint8_t, 4>& b) { return uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24; }
constexpr const char* kNames[] = {"packet", "clear", "source", "copy", "prompt", "draw", "vertex (floats)", "vertex (bytes)", "projection", "position matrix row", "normal matrix row",
    "fixed state", "texture", "texture wrap", "material", "tev registers", "tev konst", "texture matrices", "texgens", "post words", "post matrices", "pixel", "lights", "material colors",
    "channels", "fog", "indirect", "indirect commands", "texture bank", "blend", "reticle", "aim"};
static_assert(std::size(kNames) == size_t(PacketField::count));
}
const char* packet_field_name(PacketField field) { return size_t(field) < std::size(kNames) ? kNames[size_t(field)] : "?"; }
PacketGroup packet_group(PacketField field) {
    using F = PacketField;
    switch (field) {
        case F::packet: case F::clear: case F::source: case F::copy: case F::prompt: case F::draw: return PacketGroup::order;
        case F::vertex_float: case F::vertex_byte: return PacketGroup::geometry;
        case F::projection: case F::position_row: case F::normal_row: case F::texture_bank: return PacketGroup::transforms;
        case F::texture: case F::texture_wrap: return PacketGroup::textures;
        case F::fixed: case F::blend: case F::reticle: case F::aim: return PacketGroup::state;
        default: return PacketGroup::material;
    }
}

uint64_t TextureNames::name(const std::shared_ptr<const TexturePixels>& texture) {
    if (!texture) return 0;
    Entry& entry = names_[texture.get()];
    if (entry.texture.lock() == texture) return entry.name;
    texture->wait();
    uint64_t h = mix(kSeed, uint64_t(texture->channels) | uint64_t(texture->gpu_only) << 8 | uint64_t(texture->bc7) << 9);
    h = mix(h, texture->guest_address);   // zero except for a screen copy
    for (const auto& level : texture->levels) { h = mix(h, uint64_t(level.width) << 32 | level.height); h = mix_bytes(h, level.rgba.data(), level.rgba.size()); }
    entry = {texture, h | 1};
    return entry.name;
}
uint64_t TextureNames::copy(const std::shared_ptr<const TexturePixels>& target) {
    if (!target) return 0;
    if (names_.size() > 20000) std::erase_if(names_, [](const auto& e) { return e.second.texture.expired(); });
    const uint64_t h = mix(mix(kSeed, target->guest_address), ++copies_) | 1;
    names_[target.get()] = {target, h};
    return h;
}

void describe_packet(const FramePacket& packet, TextureNames& names, PacketVisitor& v) {
    using F = PacketField;
    const auto words = [&](F field, std::initializer_list<uint32_t> values) { v.words(field, values.begin(), values.size()); };
    const auto rows = [&](F field, const auto& matrix) { static_assert(sizeof(matrix) % 4 == 0); v.floats(field, reinterpret_cast<const float*>(&matrix), sizeof(matrix) / 4); };
    const auto raw = [&](F field, const auto& array) { v.words(field, array.data(), array.size()); };
    words(F::packet, {uint32_t(packet.draws.size()), uint32_t(packet.present), uint32_t(packet.black_output), uint32_t(packet.clear_after_copy), uint32_t(packet.clear_only), uint32_t(packet.overlay_only), uint32_t(packet.replay)});
    words(F::clear, {packed(packet.clear_color), packet.clear_depth, packet.xfb});
    raw(F::source, packet.display_source);
    v.floats(F::aim, packet.aim_consumed.data(), 2);
    const auto prompt = [&](const PromptDraw& p) {
        words(F::prompt, {uint32_t(p.description.action), uint32_t(p.description.alternatives.size()), uint32_t(p.compact), uint32_t(p.description.lines.size())});
        rows(F::prompt, p.efb_corners); rows(F::prompt, p.alpha); rows(F::prompt, p.clip); rows(F::prompt, p.tint);
    };
    for (const auto& p : packet.prompts) prompt(p);
    for (const auto& draw : packet.draws) {
        const auto vertices = draw.vertex_view();
        const auto indices = draw.index_view();
        words(F::draw, {draw.primitive, uint32_t(indices.size()), draw.callsite});
        uint64_t used = 0;
        for (const uint32_t i : indices) {
            const Vertex& x = vertices[i];
            float f[28]; std::memcpy(f, x.position.data(), 12); std::memcpy(f + 3, x.normal.data(), 36); std::memcpy(f + 12, x.texcoord.data(), 64);
            v.floats(F::vertex_float, f, 28);
            uint32_t b[5] = {packed(x.color[0]), packed(x.color[1]), x.position_matrix, 0, 0};
            std::memcpy(b + 3, x.texture_matrix.data(), 8);
            v.words(F::vertex_byte, b, 5);
            used |= uint64_t(1) << (x.position_matrix & 63);
        }
        const State& state = *draw.state; const Transforms& t = *draw.transforms;
        const bool indexed = state.descriptors[0] != Mode::none;
        rows(F::projection, t.projection);
        words(F::position_row, {uint32_t(indexed), indexed ? 0 : t.current});
        if (!indexed) used = uint64_t(1) << (t.current & 63);
        for (uint32_t row = 0; row < 64; ++row) if (used >> row & 1) for (uint32_t k = row; k < std::min(row + 3, 64u); ++k) {
            v.floats(F::position_row, t.position_rows[k].data(), 4);
            const uint32_t loaded = t.loaded_normal_rows[k]; v.words(F::normal_row, &loaded, 1);
            if (loaded) v.floats(F::normal_row, t.normal_rows[k].data(), 3);
        }
        uint32_t textured = 0;
        for (size_t a = 1; a < 9; ++a) textured |= uint32_t(state.descriptors[a] != Mode::none) << a;
        words(F::fixed, {state.cull, textured, uint32_t(state.viewport.has_value()), uint32_t(state.scissor.has_value())});
        if (state.viewport) v.floats(F::fixed, state.viewport->data(), 6);
        if (state.scissor) { uint32_t s[4]; std::memcpy(s, state.scissor->data(), 16); v.words(F::fixed, s, 4); }
        for (size_t map = 0; map < 8; ++map) { const uint64_t n = names.name(map ? draw.texture_maps[map - 1] : draw.texture); words(F::texture, {uint32_t(n), uint32_t(n >> 32)}); }
        uint32_t wrap[8]; for (size_t i = 0; i < 8; ++i) wrap[i] = draw.texture_wrap[i];
        v.words(F::texture_wrap, wrap, 8);
        const TevMaterial& m = draw.material;
        words(F::material, {m.stages, m.indirect_order, packed(m.swaps)});
        for (uint32_t s = 0; s < std::min<uint32_t>(m.stages, 16); ++s) words(F::material, {m.stage[s].color, m.stage[s].alpha, m.stage[s].order, m.stage[s].konst, m.stage[s].indirect});
        const DrawUniform& u = *draw.uniforms;
        rows(F::registers, u.registers); rows(F::konst, u.konst); rows(F::tex_rows, u.tex_rows); raw(F::tex_gens, u.tex_gens); raw(F::tex_posts, u.tex_posts); rows(F::post_rows, u.post_rows);
        raw(F::pixel, u.pixel); rows(F::lights, u.lights); rows(F::colors, u.materials); rows(F::colors, u.ambient); raw(F::channels, u.channels); raw(F::fog, u.fog); raw(F::indirect, u.indirect); raw(F::ind_cmd, u.ind_cmd);
        words(F::texture_bank, {uint32_t(bool(draw.texture_bank))});
        if (draw.texture_bank) rows(F::texture_bank, draw.texture_bank->rows);
        words(F::blend, {draw.blend.mode, draw.blend.source, draw.blend.destination, draw.blend.logic, uint32_t(draw.blend.color_write), uint32_t(draw.blend.alpha_write)});
        words(F::reticle, {uint32_t(draw.reticle), uint32_t(draw.aim_exact), uint32_t(draw.layer), uint32_t(draw.wake), uint32_t(draw.late_aim), draw.ui_dim});
        v.floats(F::aim, draw.aim_ref.data(), 2);
        if (draw.native_prompt) prompt(*draw.native_prompt);
    }
    if (packet.texture_copy) {   // after the draws, which can still read the copy before
        const uint64_t n = names.copy(packet.texture_copy->target);
        raw(F::copy, packet.texture_copy->source); words(F::copy, {uint32_t(n), uint32_t(n >> 32)});
    }
}

std::string digest_line(const FrameDigest& d) {
    char text[256];
    int n = std::snprintf(text, sizeof text, "frame %llu packets %u draws %u", (unsigned long long)d.frame, d.packets, d.draws);
    static constexpr const char* names[] = {"order", "geometry", "transforms", "textures", "material", "state"};
    for (size_t i = 0; i < d.group.size(); ++i) n += std::snprintf(text + n, sizeof text - size_t(n), " %s %016llX", names[i], (unsigned long long)d.group[i]);
    return text;
}

struct PacketRecorder::Sink final : PacketVisitor {
    std::array<uint64_t, size_t(PacketGroup::count)> h{};
    std::FILE* file = nullptr;
    void add(PacketField field, bool is_words, const void* values, size_t count) {
        uint64_t& x = h[size_t(packet_group(field))];
        x = mix_bytes(mix(x, uint64_t(field)), static_cast<const uint8_t*>(values), count * 4);
        if (!file) return;
        const PacketRecordHead head{uint8_t(field), uint8_t(is_words), {}, uint32_t(count)};
        std::fwrite(&head, sizeof head, 1, file); std::fwrite(values, 4, count, file);
    }
    void floats(PacketField field, const float* values, size_t count) override { add(field, false, values, count); }
    void words(PacketField field, const uint32_t* values, size_t count) override { add(field, true, values, count); }
};
PacketRecorder::PacketRecorder() : sink_(std::make_unique<Sink>()) { sink_->h.fill(kSeed); }
PacketRecorder::~PacketRecorder() = default;
std::optional<FrameDigest> PacketRecorder::add(const FramePacket& packet) {
    sink_->file = digest_.frame >= from_ && digest_.frame < to_ ? file_ : nullptr;
    describe_packet(packet, names_, *sink_);
    ++digest_.packets; digest_.draws += uint32_t(packet.draws.size());
    if (!packet.present) return {};
    FrameDigest done = digest_;
    done.group = sink_->h;
    sink_->h.fill(kSeed);
    digest_ = {digest_.frame + 1};
    return done;
}
}
