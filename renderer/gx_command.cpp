#include "gx_command.h"
#include "../runtime/gx_write_watch.h"
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace gx {
namespace {
uint32_t be32(const std::byte* p) { uint32_t v; std::memcpy(&v, p, 4); return __builtin_bswap32(v); }
uint32_t be16(const std::byte* p) { return std::to_integer<uint32_t>(p[0]) << 8 | std::to_integer<uint32_t>(p[1]); }
std::array<float, 4> rgba(uint32_t v) { return {float(v >> 24) / 255.f, float((v >> 16) & 255) / 255.f, float((v >> 8) & 255) / 255.f, float(v & 255) / 255.f}; }
// Copies words and says whether one of them is another one now.
template<bool Swap> bool store(uint32_t* to, const void* from, uint32_t count) {
    const auto* p = static_cast<const std::byte*>(from); uint32_t changed = 0, i = 0;
#ifdef __ARM_NEON
    if (count >= 4) {
        uint32x4_t any = vdupq_n_u32(0);
        for (; i + 4 <= count; i += 4) { uint8x16_t bytes = vld1q_u8(reinterpret_cast<const uint8_t*>(p + i * 4)); if (Swap) bytes = vrev32q_u8(bytes); const uint32x4_t v = vreinterpretq_u32_u8(bytes); any = vorrq_u32(any, veorq_u32(v, vld1q_u32(to + i))); vst1q_u32(to + i, v); }
        const uint32x2_t half = vorr_u32(vget_low_u32(any), vget_high_u32(any)); changed = vget_lane_u32(vpmax_u32(half, half), 0);
    }
#endif
    for (; i < count; ++i) { uint32_t v; std::memcpy(&v, p + i * 4, 4); if (Swap) v = __builtin_bswap32(v); changed |= to[i] ^ v; to[i] = v; }
    return changed;
}
float signed_color(uint32_t v) { return float(int32_t(v << 21) >> 21) / 255.f; }
constexpr uint32_t kColorRegister = 0xE0;
uint32_t kind(uint8_t op) { return (op & 0xF8) < 0xA8 ? 0 : (op & 0xF8) < 0xB8 ? 1 : 2; }   // triangles, lines, points
constexpr uint8_t kTopology[] = {0x90, 0xA8, 0xB8};   // the lists of each: what the indices of a run spell out
}
CommandProcessor::CommandProcessor(Memory memory, CommandSink& sink) : memory_(memory), sink_(sink), tmem_(1u << 20), verify_(std::getenv("UC_GX_CACHE_VERIFY") != nullptr) {}
float CommandProcessor::value(uint32_t address) const { return std::bit_cast<float>(xf_[address]); }

void CommandProcessor::restored() {
    auto& t = transforms_.edit(); t.current = xf_[0x1018] & 63;
    for (uint32_t row = 0; row < 64; ++row) for (uint32_t k = 0; k < 4; ++k) t.position_rows[row][k] = value(row * 4 + k);
    for (uint32_t row = 0; row < 32; ++row) for (uint32_t k = 0; k < 3; ++k) t.normal_rows[row][k] = value(0x400 + row * 3 + k);
    state_dirty_ = stages_dirty_ = uniforms_dirty_ = matrices_dirty_ = projection_dirty_ = textures_dirty_ = bank_dirty_ = true; formats_dirty_ = lights_dirty_ = 0xFF; layouts_known_ = 0; rows_written_ = 0; normal_rows_written_ = 0;
}
void CommandProcessor::cp(uint32_t reg, uint32_t value) {
    if (cp_[reg] == value) return;
    cp_[reg] = value;
    if (reg == 0x50 || reg == 0x60 || reg >= 0xA0) { state_dirty_ = true; layouts_known_ = 0; }   // which attributes there are, and the arrays
    else if (reg >= 0x70 && reg < 0xA0 && (reg & 15) < 8) { state_dirty_ = true; formats_dirty_ |= uint8_t(1u << (reg & 7)); layouts_known_ &= uint8_t(~(1u << (reg & 7))); }
}
template<bool Swap> void CommandProcessor::xf(uint32_t address, uint32_t count, const void* words) {
    if (address >= xf_.size() || count > xf_.size() - address) throw Error(ErrorCode::layout, address, xf_.size(), count);
    // Most writes repeat what is there. Only a change makes the next draw build a block again.
    const bool changed = store<Swap>(&xf_[address], words, count);
    const uint32_t end = address + count;
    if (address < 0x100) {   // position and texture matrices share these rows
        const uint32_t first = address / 4, last = std::min(64u, (end + 3) / 4); const uint64_t rows = (last - first == 64 ? ~uint64_t(0) : (uint64_t(1) << (last - first)) - 1) << first;
        if (!changed && !(rows & ~rows_written_)) return;
        rows_written_ |= rows; auto& t = transforms_.edit(); std::memcpy(&t.position_rows[first], &xf_[first * 4], (last - first) * 16);
        t.loaded_rows |= rows;
        if (rows & texture_rows_) matrices_dirty_ = true;
        bank_dirty_ = true; ++versions_.rows;
    } else if (address >= 0x400 && address < 0x460) {
        const uint32_t first = (address - 0x400) / 3, last = std::min(32u, (end - 0x400 + 2) / 3); const uint32_t rows = uint32_t(((uint64_t(1) << (last - first)) - 1) << first);
        if (!changed && !(rows & ~normal_rows_written_)) return;
        normal_rows_written_ |= rows; auto& t = transforms_.edit(); std::memcpy(&t.normal_rows[first], &xf_[0x400 + first * 3], (last - first) * 12);
        t.loaded_normal_rows |= rows;
        ++versions_.normals;
    } else if (!changed) return;
    else if (address >= 0x500 && address < 0x600) matrices_dirty_ = bank_dirty_ = true;
    else if (address >= 0x600) {
        if (address < 0x680) for (uint32_t light = (address - 0x600) / 16; light < std::min(8u, (end - 0x600 + 15) / 16); ++light) lights_dirty_ |= uint8_t(1u << light);
        if (address <= 0x1011 && end > 0x1009) uniforms_dirty_ = true;
        if (end > 0x1040) uniforms_dirty_ = true;
        if (address <= 0x101F && end > 0x101A) state_dirty_ = true;
        if (address <= 0x1019 && end > 0x1018) { matrices_dirty_ = true; const uint32_t current = xf_[0x1018] & 63; if (transforms_->current != current) { transforms_.edit().current = current; ++versions_.rows; } }
        if (address <= 0x1026 && end > 0x1020) projection_dirty_ = true;
        if (end > 0x1050) matrices_dirty_ = true;
    }
}
void CommandProcessor::bp(uint32_t word) {
    const uint32_t reg = word >> 24, given = word & 0xFFFFFF;
    if (reg == 0xFE) { mask_ = given; return; }
    const uint32_t before = bp_[reg], after = (before & ~mask_) | (given & mask_);
    mask_ = 0xFFFFFF; bp_[reg] = after;
    if (reg >= kColorRegister && reg <= 0xE7) { color(reg, after & 0x800000, signed_color(after), signed_color(after >> 12)); return; }   // two banks behind one address, so the old value says nothing
    if (reg == 0x52) { copy(); return; }
    if (reg == 0x65) {
        const size_t offset = size_t(after & 1023) << 9, size = size_t((after >> 10) & 2047) * 32;
        if (offset > tmem_.size() || size > tmem_.size() - offset) throw Error(ErrorCode::layout, 0x65, tmem_.size(), offset + size);
        load_palette((bp_[0x64] & 0xFFFFFF) << 5, offset, size); textures_dirty_ = true;
        return;
    }
    if (reg == 0x66) { textures_dirty_ = true; return; }   // texture cache invalidated: memory may hold another picture
    if (before != after) bp_changed(reg);
}
void CommandProcessor::color(uint32_t reg, bool konst, float low, float high) {
    const uint32_t index = (reg - kColorRegister) / 2, a = reg & 1 ? 2 : 0, b = reg & 1 ? 1 : 3; const auto& now = konst ? uniforms_->konst[index] : uniforms_->registers[index];
    if (std::bit_cast<uint32_t>(now[a]) == std::bit_cast<uint32_t>(low) && std::bit_cast<uint32_t>(now[b]) == std::bit_cast<uint32_t>(high)) return;
    auto& u = uniforms_.edit(); auto& to = konst ? u.konst[index] : u.registers[index]; to[a] = low; to[b] = high; ++versions_.registers;
}
void CommandProcessor::bp_changed(uint32_t reg) {
    if (reg == 0x20 || reg == 0x21 || reg == 0x59) state_dirty_ = true;
    else if (reg >= 0x80 && reg <= 0xBB) textures_dirty_ = true;
    else if (reg < 0x20 || (reg >= 0x25 && reg <= 0x2F) || reg == 0x40 || reg == 0x41 || reg == 0x42 || reg >= 0xC0) {
        if (reg == 0 || (reg >= 0x10 && reg < 0x20) || (reg >= 0x27 && reg <= 0x2F) || (reg >= 0xC0 && reg < 0xE0) || reg >= 0xF6) stages_dirty_ = true;
        if ((reg >= 6 && reg < 0xF) || (reg >= 0x25 && reg <= 0x27) || (reg >= 0x40 && reg <= 0x42) || (reg >= 0xEE && reg <= 0xF3)) uniforms_dirty_ = true;
        if (reg == 0) state_dirty_ = true;
        if ((reg >= 0x10 && reg < 0x20) || reg == 0 || reg == 0x27 || (reg >= 0x28 && reg <= 0x2F)) textures_dirty_ = true;
    }
}
void CommandProcessor::refresh_state() {
    State& s = state_.edit(); s.viewport.reset(); s.scissor.reset();
    const uint32_t low = cp_[0x50], high = cp_[0x60];
    for (size_t i = 0; i < 9; ++i) s.descriptors[i] = low & (1u << i) ? Mode::direct : Mode::none;
    for (size_t i = 0; i < 4; ++i) s.descriptors[9 + i] = Mode((low >> (9 + i * 2)) & 3);
    for (size_t i = 0; i < 8; ++i) s.descriptors[13 + i] = Mode((high >> (i * 2)) & 3);
    for (size_t vat = 0; vat < 8; ++vat) {
        if (!(formats_dirty_ >> vat & 1)) continue;
        const uint32_t a = cp_[0x70 + vat], b = cp_[0x80 + vat], c = cp_[0x90 + vat]; auto& f = s.formats[vat];
        f[9] = {Type((a >> 1) & 7), uint8_t(2 + (a & 1)), uint8_t((a >> 4) & 31)};
        f[10] = {Type((a >> 10) & 7), uint8_t(a & 512 ? 9 : 3), 0, Color::rgba8, bool(a >> 31)};
        f[11].color = Color((a >> 14) & 7); f[12].color = Color((a >> 18) & 7);
        const auto texture = [&](size_t attribute, uint32_t word, unsigned bit, uint32_t fraction) { f[attribute] = {Type((word >> (bit + 1)) & 7), uint8_t(1 + ((word >> bit) & 1)), uint8_t(fraction & 31)}; };
        texture(13, a, 21, a >> 25); texture(14, b, 0, b >> 4); texture(15, b, 9, b >> 13); texture(16, b, 18, b >> 22);
        texture(17, b, 27, c); texture(18, c, 5, c >> 9); texture(19, c, 14, c >> 18); texture(20, c, 23, c >> 27);
    }
    for (size_t i = 0; i < 16; ++i) s.arrays[i] = {cp_[0xA0 + i], uint8_t(cp_[0xB0 + i])};
    s.cull = uint8_t((bp_[0] >> 14) & 3);
    const float width = value(0x101A) * 2, height = -value(0x101B) * 2;
    if (width != 0 || height != 0) {
        const float far_z = value(0x101F) / 16777216.f, range = value(0x101C) / 16777216.f;
        std::array<float, 6> v{value(0x101D) - width / 2 - 342, value(0x101E) - height / 2 - 342, width, height, far_z - range, far_z};
        for (const float f : v) if (!std::isfinite(f)) throw Error(ErrorCode::layout, 0x101A, 6, 0);
        for (size_t i = 4; i < 6; ++i) v[i] = std::clamp(v[i], 0.f, 1.f);
        s.viewport = v;
    }
    const uint32_t top = bp_[0x20], bottom = bp_[0x21], offset = bp_[0x59];
    if (bottom) {
        const int32_t x = int32_t(offset & 1023) * 2, y = int32_t((offset >> 10) & 1023) * 2;
        const int32_t left = int32_t((top >> 12) & 2047), upper = int32_t(top & 2047), right = int32_t((bottom >> 12) & 2047), lower = int32_t(bottom & 2047);
        s.scissor = std::array<int32_t, 4>{left - x, upper - y, right - left + 1, lower - upper + 1};
    }
    state_dirty_ = false; formats_dirty_ = 0; bank_dirty_ = true; ++versions_.state;
}
void CommandProcessor::refresh_stages() {
    TevMaterial m;
    m.stages = ((bp_[0] >> 10) & 15) + 1; m.indirect_order = bp_[0x27];
    for (size_t i = 0; i < 4; ++i) m.swaps[i] = uint8_t((bp_[0xF6 + i * 2] & 15) | ((bp_[0xF7 + i * 2] & 15) << 4));
    for (size_t i = 0; i < m.stages; ++i) m.stage[i] = {bp_[0xC0 + i * 2], bp_[0xC1 + i * 2], (bp_[0x28 + i / 2] >> ((i % 2) * 12)) & 4095, (bp_[0xF6 + i / 2] >> (4 + (i % 2) * 10)) & 1023, bp_[0x10 + i]};
    material_ = m; stages_dirty_ = false; ++versions_.program;
    std::array<uint32_t, 16> commands{}; std::copy_n(&bp_[0x10], m.stages, commands.begin());
    if (!std::equal(commands.begin(), commands.end(), uniforms_->ind_cmd.begin())) std::copy(commands.begin(), commands.end(), uniforms_.edit().ind_cmd.begin());
}
void CommandProcessor::refresh_uniforms() {
    auto& u = uniforms_.edit();
    u.pixel = {bp_[0xF3], bp_[0x40] & 31, bp_[0x42] & 511, xf_[0x1009] & 3};
    for (size_t i = 0; i < 5; ++i) u.fog[i] = bp_[0xEE + i];
    for (size_t i = 0; i < 9; ++i) u.indirect[i] = bp_[6 + i];
    u.indirect[9] = bp_[0x27]; u.indirect[10] = bp_[0x25]; u.indirect[11] = bp_[0x26];
    const auto materials = u.materials, ambient = u.ambient;
    for (size_t i = 0; i < 2; ++i) { u.materials[i] = rgba(xf_[0x100C + i]); u.ambient[i] = rgba(xf_[0x100A + i]); }
    if (materials != u.materials || ambient != u.ambient) ++versions_.lights;
    for (size_t i = 0; i < 4; ++i) u.channels[i] = xf_[0x100E + i];
    for (uint32_t i = 0; i < 8; ++i) { u.tex_gens[i] = xf_[0x1040 + i]; u.tex_posts[i] = xf_[0x1050 + i]; }
    const uint32_t b = bp_[0x41];
    blend_ = {uint8_t(b & 0x800 ? 3 : b & 2 ? 2 : b & 1 ? 1 : 0), uint8_t((b >> 8) & 7), uint8_t((b >> 5) & 7), uint8_t((b >> 12) & 15), bool(b & 8), bool(b & 16)};
    uniforms_dirty_ = false; ++versions_.few; ++versions_.program;
}
void CommandProcessor::refresh_lights() {
    auto& u = uniforms_.edit(); ++versions_.lights;
    for (; lights_dirty_; lights_dirty_ &= uint8_t(lights_dirty_ - 1)) {
        const uint32_t i = uint32_t(std::countr_zero(lights_dirty_)), base = 0x600 + i * 16; auto& light = u.lights[i];
        for (uint32_t lane = 0; lane < 4; ++lane) light.color[lane] = float((xf_[base + 3] >> (24 - lane * 8)) & 255);
        for (uint32_t k = 0; k < 3; ++k) { light.cosine[k] = value(base + 4 + k); light.distance[k] = value(base + 7 + k); light.position[k] = value(base + 10 + k); light.direction[k] = value(base + 13 + k); }
    }
}
void CommandProcessor::refresh_projection() {
    std::array<float, 6> p; for (uint32_t i = 0; i < 6; ++i) p[i] = value(0x1020 + i);
    transforms_.edit().projection = make_projection(p, xf_[0x1026]); projection_dirty_ = false; ++versions_.projection;
}
// Whether nothing of a kept mesh can be in the picture. Only what this needs is made up to date; the rest waits for the next draw, with its textures. Small viewports are
// left alone: they belong to shadows and other textures. So are points and lines, whose width the vertices do not tell.
bool CommandProcessor::outside(const Run& run) {
    if (clip_ < 0) { const char* text = std::getenv("UC_GX_CLIP"); clip_ = text ? std::atoi(text) : sink_.at_once(); }
    if (!clip_ || !run.box.valid || kTopology[kind(run.op)] >= 0xA8) return false;
    if (state_dirty_) refresh_state();
    if (projection_dirty_) refresh_projection();
    if (const auto& v = state_->viewport; v && !((*v)[2] >= 128 && (*v)[3] >= 128)) return false;
    const bool indexed = state_->descriptors[0] != Mode::none; const unsigned sides = run.box.outside(*transforms_, indexed);
    if (!sides) return false;
    ++stats.outside; if (clip_ == 1) return true;
    if (!beyond_side(run.mesh->vertices, *transforms_, indexed, sides)) throw std::logic_error("a mesh that would be left out is in the picture");
    return false;
}
void CommandProcessor::refresh() {
    if (state_dirty_) refresh_state();
    if (projection_dirty_) refresh_projection();
    if (stages_dirty_) refresh_stages();
    if (uniforms_dirty_) refresh_uniforms();
    if (lights_dirty_) refresh_lights();
    if (matrices_dirty_) {
        std::array<std::array<float, 4>, 24> rows, posts; texture_rows_ = 0;
        for (uint32_t i = 0; i < 8; ++i) {
            const uint32_t id = i < 4 ? (xf_[0x1018] >> (6 + i * 6)) & 63 : (xf_[0x1019] >> ((i - 4) * 6)) & 63, post = xf_[0x1050 + i] & 63;
            for (uint32_t row = 0; row < 3; ++row) { texture_rows_ |= uint64_t(1) << ((id + row) & 63); std::memcpy(&rows[i * 3 + row], &xf_[((id + row) & 63) * 4], 16); std::memcpy(&posts[i * 3 + row], &xf_[0x500 + ((post + row) & 63) * 4], 16); }
        }
        if (std::memcmp(&rows, &uniforms_->tex_rows, sizeof rows) || std::memcmp(&posts, &uniforms_->post_rows, sizeof posts)) { auto& u = uniforms_.edit(); if (std::memcmp(&posts, &u.post_rows, sizeof posts)) ++versions_.program; u.tex_rows = rows; u.post_rows = posts; ++versions_.coords; }
        matrices_dirty_ = false;
    }
    if (bank_dirty_) {
        bank_.reset(); bank_dirty_ = false;
        if (has_texture_matrix_index(*state_)) {
            auto bank = std::make_shared<TextureBank>();
            for (uint32_t id = 0; id < 126; ++id) for (uint32_t row = 0; row < 3; ++row) for (uint32_t k = 0; k < 4; ++k) bank->rows[id * 3 + row][k] = value((id < 64 ? 0 : 0x500) + (((id & 63) + row) & 63) * 4 + k);
            bank_ = std::move(bank);
        }
    }
    if (textures_dirty_) bind_textures();
}
void CommandProcessor::bind_textures() {
    uint32_t maps = 0;
    for (uint32_t i = 0; i < material_.stages; ++i) {
        const auto& stage = material_.stage[i];
        if (stage.order & 64) maps |= 1u << (stage.order & 7);
        if (stage.indirect) maps |= 1u << ((bp_[0x27] >> ((stage.indirect & 3) * 6)) & 7);
    }
    bool changed = false;
    for (uint32_t map = 0; map < 8; ++map) {
        std::shared_ptr<const TexturePixels> pixels; uint8_t wrap = 0;
        if (maps & (1u << map)) {
            const uint32_t bank = map < 4 ? map : map + 28, mode = bp_[0x80 + bank], address = (bp_[0x94 + bank] & 0xFFFFFF) << 5;
            if (address) { wrap = uint8_t(mode); pixels = texture(bank, bp_[0x88 + bank], mode, address); }   // 0: never set
        }
        if (pixels != textures_[map] || wrap != wrap_[map]) { textures_[map] = std::move(pixels); wrap_[map] = wrap; changed = true; }
    }
    textures_dirty_ = false; if (changed) ++versions_.textures;
}
std::shared_ptr<const TexturePixels> CommandProcessor::texture(uint32_t bank, uint32_t image, uint32_t mode, uint32_t address) {
    const TextureDesc desc{(image & 1023) + 1, ((image >> 10) & 1023) + 1, TextureFormat((image >> 20) & 15), uint8_t((mode >> 5) & 3 ? ((bp_[0x84 + bank] >> 8) & 255) / 16 + 1 : 1)};
    if (const auto found = copy_marks_ & copy_mark(address) ? copies_.find(address) : copies_.end(); found != copies_.end()) {
        const auto& pixels = *found->second;
        const auto format = pixels.channels == TextureChannels::alpha_intensity ? TextureFormat::i8 : pixels.channels == TextureChannels::rgb565 ? TextureFormat::rgb565 : TextureFormat::rgba8;
        if (desc.format == format && desc.width <= pixels.levels[0].width && desc.height <= pixels.levels[0].height) return found->second;
    }
    PaletteView palette; Bound now{image & 0xFFFFFF, desc.levels, 0, 0, nullptr}; bool known = true;   // known: the palette has an id
    if (desc.format == TextureFormat::c4 || desc.format == TextureFormat::c8 || desc.format == TextureFormat::c14x2) {
        const uint32_t tlut = bp_[0x98 + bank]; const size_t offset = size_t(tlut & 1023) << 9, size = desc.format == TextureFormat::c4 ? 32 : desc.format == TextureFormat::c8 ? 512 : 32768;
        if (offset > tmem_.size() || size > tmem_.size() - offset) throw Error(ErrorCode::layout, 0x98 + bank, tmem_.size(), offset + size);
        palette = {PaletteFormat((tlut >> 10) & 3), std::span<const std::byte>(tmem_).subspan(offset, size)};
        const Loaded& first = loaded_[offset >> 9]; now.format = (tlut >> 10) & 3; now.palette = first.id; known = first.id && first.size >= size;
        for (size_t k = 1; known && k < size >> 9; ++k) known = loaded_[(offset >> 9) + k].id == first.id + k;
    }
    if (bound_version_ != cache_.version()) { bound_.clear(); bound_version_ = cache_.version(); }
    if (known) if (const auto* found = bound_.find(address))
        for (const auto& b : *found) if (b.image == now.image && b.levels == now.levels && b.format == now.format && b.palette == now.palette) { if (auto pixels = cache_.again(b.handle)) {
            if (verify_ && cache_.snapshot(address, desc, memory_.read(address, encoded_texture_size(desc)), palette) != pixels && ++stats.stale <= 8) std::fprintf(stderr, "[gx-stream] a kept texture is out of date: %08X\n", address);
            return pixels; } break; }
    auto pixels = cache_.snapshot(address, desc, memory_.read(address, encoded_texture_size(desc)), palette);
    if (bound_version_ != cache_.version()) { bound_.clear(); bound_version_ = cache_.version(); }
    if (known && (now.handle = cache_.last())) {
        auto& all = bound_[address]; const auto same = std::find_if(all.begin(), all.end(), [&](const Bound& b) { return b.image == now.image && b.levels == now.levels && b.format == now.format && b.palette == now.palette; });
        if (same != all.end()) *same = now; else { if (all.size() >= 16) all.clear(); all.push_back(now); }
    }
    return pixels;
}
// A palette goes to texture memory again and again. Its bytes are read only if somebody has written them, and copied only if another one took its place.
void CommandProcessor::load_palette(uint32_t address, size_t offset, size_t size) {
    const auto bytes = memory_.read(address, size); if (!size) return;
    if (palettes_.size() > 4096) { palettes_.clear(); }
    auto& palette = palettes_[uint64_t(address) << 32 | size];
    if (!palette.id || written_since(address, size, palette.stamp)) {
        palette.stamp = watch_stamp();
        if (!palette.id || !same_bytes(palette.bytes, bytes)) { palette.bytes.assign(bytes.begin(), bytes.end()); if (++palette_ids_ >> 25) { palettes_.clear(); loaded_.fill({}); bound_.clear(); palette_ids_ = 0; std::copy(bytes.begin(), bytes.end(), tmem_.begin() + ptrdiff_t(offset)); return; } palette.id = palette_ids_; }
    }
    const size_t first = offset >> 9, blocks = (size + 511) >> 9; bool there = true;   // 64 KB at most: 128 blocks
    for (size_t k = 0; k < blocks; ++k) if (auto& block = loaded_[first + k]; block.id != (palette.id << 7 | uint32_t(k)) || block.size != size - k * 512) { there = false; block = {palette.id << 7 | uint32_t(k), uint32_t(size - k * 512)}; }
    if (verify_ && (!same_bytes(palette.bytes, bytes) || (there && !same_bytes(std::span<const std::byte>(tmem_).subspan(offset, size), bytes))) && ++stats.stale <= 8) std::fprintf(stderr, "[gx-stream] a kept palette is out of date: %08X\n", address);
    if (!there) std::copy(palette.bytes.begin(), palette.bytes.end(), tmem_.begin() + ptrdiff_t(offset));
}
void CommandProcessor::copy() {
    CopyCommand command; const uint32_t control = bp_[0x52];
    command.present = control & 0x4000; command.clear = control & 0x800;
    command.source = {bp_[0x49] & 1023, (bp_[0x49] >> 10) & 1023, (bp_[0x4A] & 1023) + 1, ((bp_[0x4A] >> 10) & 1023) + 1};
    command.clear_color = clear_color(); command.clear_depth = clear_depth();
    command.address = (bp_[0x4B] & 0xFFFFFF) << 5;
    if (!command.present) {
        const uint32_t encoded = (control >> 3) & 15, format = (encoded >> 1) | ((encoded & 1) << 3);
        if (format != 4 && format != 6 && format != 7) throw Error(ErrorCode::layout, 0x52, 6, format);
        auto target = std::make_shared<TexturePixels>(); target->gpu_only = true; target->guest_address = command.address;
        target->channels = format == 7 ? TextureChannels::alpha_intensity : format == 4 ? TextureChannels::rgb565 : TextureChannels::rgba;
        uint32_t width = command.source[2], height = command.source[3];
        if (control & 0x200) { width = std::max(1u, width / 2); height = std::max(1u, height / 2); }
        for (;;) { target->levels.push_back({width, height, {}}); if (width == 1 && height == 1) break; width = std::max(1u, width / 2); height = std::max(1u, height / 2); }
        command.target = target; copies_[command.address] = std::move(target); copy_marks_ |= copy_mark(command.address); textures_dirty_ = true;
    }
    sink_.copy(command);
}
void CommandProcessor::end_picture() {
    ++frame_; lists_.erase_part(frame_ % 64, 64, [&](uint32_t, const List& list) { return frame_ - list.used > 256; });
}
const VertexLayout& CommandProcessor::layout(uint8_t vat) {
    if (!(layouts_known_ & (1u << vat))) { layouts_[vat] = VertexLayout(*state_, vat, 0); layouts_known_ |= uint8_t(1u << vat); }
    return layouts_[vat];
}
// A renderer that draws at once trusts the versions: a part that differs from the last draw's needs another version. UC_GX_CACHE_VERIFY=1 looks at the parts.
struct CommandProcessor::Verified { Versions versions{}; State state; Transforms transforms; DrawUniform uniforms; TevMaterial material; BlendState blend; std::array<std::shared_ptr<const TexturePixels>, 8> textures; std::array<uint8_t, 8> wrap{}; };
void CommandProcessor::verify_versions() {
    if (!verified_) verified_ = std::make_shared<Verified>();
    auto& was = *verified_; const auto& now = versions_; const auto& t = *transforms_; const auto& u = *uniforms_; const auto& s = *state_;
    const auto check = [&](const char* part, uintptr_t before, uintptr_t after, bool same) { if (before == after && !same && ++stats.stale <= 8) std::fprintf(stderr, "[gx-stream] the %s changed without a new version, draw %llu\n", part, (unsigned long long)stats.draws); };
    const auto light = [](const LightUniform& a, const LightUniform& b) { return a.color == b.color && a.cosine == b.cosine && a.distance == b.distance && a.position == b.position && a.direction == b.direction; };
    const auto stage = [](const TevStage& a, const TevStage& b) { return a.color == b.color && a.alpha == b.alpha && a.order == b.order && a.konst == b.konst && a.indirect == b.indirect; };
    const auto& v = was.versions; const auto& ot = was.transforms; const auto& ou = was.uniforms; const auto& m = material_; const auto& om = was.material; const auto& b = blend_; const auto& ob = was.blend;
    // The post matrices choose the program too: whether each does something.
    const auto posts = [](const DrawUniform& x) { static constexpr std::array<std::array<float, 4>, 3> same{{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}}; uint32_t bits = 0; for (size_t i = 0; i < 8; ++i) { bits |= uint32_t(!std::equal(same.begin(), same.end(), &x.post_rows[i * 3])) << i; bits |= uint32_t(x.post_rows[i * 3 + 2] != same[2]) << (8 + i); } return bits; };
    check("state", v.state, now.state, was.state.cull == s.cull && was.state.descriptors == s.descriptors && was.state.viewport == s.viewport && was.state.scissor == s.scissor);
    check("projection", v.projection, now.projection, ot.projection == t.projection);
    check("matrices", v.rows, now.rows, ot.position_rows == t.position_rows);
    check("normal matrices", v.normals, now.normals, ot.normal_rows == t.normal_rows && ot.loaded_normal_rows == t.loaded_normal_rows);
    check("lights", v.lights, now.lights, ou.materials == u.materials && ou.ambient == u.ambient && std::equal(u.lights.begin(), u.lights.end(), ou.lights.begin(), light));
    check("texture matrices", v.coords, now.coords, ou.tex_rows == u.tex_rows && ou.post_rows == u.post_rows);
    check("registers", v.registers, now.registers, ou.registers == u.registers && ou.konst == u.konst);
    check("pixel, fog or indirect words", v.few, now.few, ou.pixel == u.pixel && ou.fog == u.fog && ou.indirect == u.indirect);
    check("program", v.program, now.program, om.stages == m.stages && om.indirect_order == m.indirect_order && om.swaps == m.swaps && std::equal(m.stage.begin(), m.stage.end(), om.stage.begin(), stage) && ou.ind_cmd == u.ind_cmd && ou.channels == u.channels && ou.tex_gens == u.tex_gens && ou.tex_posts == u.tex_posts && posts(ou) == posts(u)
        && ou.pixel == u.pixel && ou.fog == u.fog && ou.indirect == u.indirect && ob.mode == b.mode && ob.source == b.source && ob.destination == b.destination && ob.logic == b.logic && ob.color_write == b.color_write && ob.alpha_write == b.alpha_write);
    check("textures", v.textures, now.textures, was.textures == textures_ && was.wrap == wrap_);
    was = {now, s, t, u, m, b, textures_, wrap_};
}
void CommandProcessor::draw(uint8_t primitive, uint8_t vat, std::shared_ptr<const MeshBuffers> mesh) {
    refresh(); if (verify_) verify_versions();
    if (sink_.at_once()) {
        CurrentDraw now{primitive, mesh, *state_, *transforms_, *uniforms_, material_, blend_, {}, wrap_, bank_, versions_}; for (size_t i = 0; i < 8; ++i) now.textures[i] = &textures_[i];
        ++stats.draws; stats.vertices += mesh->vertices.size(); sink_.draw_now(now); return;
    }
    DrawPacket packet;
    packet.primitive = primitive; packet.vat = vat;
    ++stats.draws; stats.vertices += mesh->vertices.size();
    packet.mesh = std::move(mesh);
    packet.state = state_; packet.transforms = transforms_; packet.uniforms = uniforms_; packet.material = material_; packet.blend = blend_; packet.texture_bank = bank_;
    packet.texture = textures_[0]; std::copy(textures_.begin() + 1, textures_.end(), packet.texture_maps.begin()); packet.texture_wrap = wrap_;
    sink_.draw(std::move(packet));
}
// The primitives from `at` on that make one mesh, and where they end. `whole`: all the bytes are there (a display list).
std::pair<std::shared_ptr<MeshBuffers>, size_t> CommandProcessor::decode_run(std::span<const std::byte> bytes, size_t at, const VertexLayout& format, bool whole, MeshSources* sources) const {
    const uint8_t op = std::to_integer<uint8_t>(bytes[at]);
    auto mesh = std::make_shared<MeshBuffers>();
    size_t p = at;
    while (p < bytes.size()) {
        const auto next = std::to_integer<uint8_t>(bytes[p]);
        if (next == 0) { ++p; continue; }
        if (!(next & 0x80) || (next & 7) != (op & 7) || kind(next) != kind(op)) break;
        const size_t left = bytes.size() - p;
        const uint32_t count = left < 3 ? 0 : be16(bytes.data() + p + 1); const size_t size = size_t(format.size) * count;
        if (left < 3 || left - 3 < size) { if (whole) throw Error(ErrorCode::truncated, uint32_t(p), 3 + size, left); break; }   // the rest is still to come
        p += 3;
        if (count) decode_primitive(*mesh, next & 0xF8, format, memory_, uint16_t(count), bytes.subspan(p, size), sources);
        p += size;
    }
    return {std::move(mesh), p};
}
CommandProcessor::LayoutKey CommandProcessor::layout_key(uint8_t vat, const VertexLayout& layout) const {
    LayoutKey key; key.formats = {cp_[0x50], cp_[0x60], cp_[0x70 + vat], cp_[0x80 + vat], cp_[0x90 + vat]};
    for (size_t i = 0; i < layout.count; ++i) if (const auto& a = layout.attributes[i]; a.index >= 9 && a.mode != Mode::none && a.mode != Mode::direct) { const uint32_t array = a.index - 9u; key.used |= 1u << array; key.address[array] = cp_[0xA0 + array]; key.stride[array] = uint8_t(cp_[0xB0 + array]); }
    return key;
}
bool CommandProcessor::same_layout(const LayoutKey& key, uint8_t vat) const {
    if (key.formats[0] != cp_[0x50] || key.formats[1] != cp_[0x60] || key.formats[2] != cp_[0x70 + vat] || key.formats[3] != cp_[0x80 + vat] || key.formats[4] != cp_[0x90 + vat]) return false;
    for (uint32_t left = key.used; left; left &= left - 1) { const uint32_t array = uint32_t(std::countr_zero(left)); if (key.address[array] != cp_[0xA0 + array] || key.stride[array] != uint8_t(cp_[0xB0 + array])) return false; }
    return true;
}
bool CommandProcessor::draw_kept(Run& kept, const List& list, std::span<const std::byte> bytes) {
    if (!kept.mesh || !same_layout(kept.key, kept.op & 7) || std::any_of(kept.sources.begin(), kept.sources.end(), [&](const auto& s) { return written_since(s.address, s.size, kept.stamp); })) return false;
    if (verify_) {
        if (state_dirty_) refresh_state();
        if (const auto again = decode_run(bytes, kept.begin, layout(kept.op & 7), true, nullptr).first; again->indices != kept.mesh->indices || std::memcmp(again->vertices.data(), kept.mesh->vertices.data(), again->vertices.size() * sizeof(Vertex)))
            if (++stats.stale <= 8) std::fprintf(stderr, "[gx-stream] a kept mesh is out of date: list %08X offset %zu, %zu vertices\n", list.address, kept.begin, again->vertices.size());
    }
    ++stats.kept; if (!kept.mesh->indices.empty() && !outside(kept)) draw(kTopology[kind(kept.op)], kept.op & 7, kept.mesh);
    return true;
}
size_t CommandProcessor::run(std::span<const std::byte> bytes, size_t at, List* list) {
    const uint8_t op = std::to_integer<uint8_t>(bytes[at]);
    Run* kept = nullptr;
    if (list) {
        for (auto& run : list->runs) if (run.begin == at) { kept = &run; break; }
        if (!kept) { kept = &list->runs.emplace_back(); kept->begin = at; kept->op = op; }
        else if (draw_kept(*kept, *list, bytes)) return kept->end;
    }
    if (state_dirty_) refresh_state();
    const VertexLayout& format = layout(op & 7);
    const uint32_t stamp = list ? watch_stamp() : 0;
    MeshSources sources{};
    auto [mesh, p] = decode_run(bytes, at, format, list != nullptr, list ? &sources : nullptr);
    ++stats.decoded; stats.decoded_vertices += mesh->vertices.size();
    if (kept) {
        kept->end = p; kept->key = layout_key(op & 7, format); kept->mesh = mesh; kept->box.build(mesh->vertices); kept->stamp = stamp; kept->sources.clear();
        for (const auto& s : sources) if (s.size) kept->sources.push_back(s);
    }
    if (!mesh->indices.empty() && kept && outside(*kept)) return p;   // also when it is read anew: the source of a list may change every picture and stay beside the picture
    if (!mesh->indices.empty()) draw(kTopology[kind(op)], op & 7, std::move(mesh));
    return p;
}
void CommandProcessor::indexed(uint32_t head, uint32_t array) {
    const uint32_t count = ((head >> 12) & 15) + 1; const auto* words = memory_.read(cp_[0xA0 + array] + (head >> 16) * (cp_[0xB0 + array] & 255), count * 4).data();
    xf<true>(head & 4095, count, words);
}
// `last`: the place after the last operation on each BP register. The same write again changes nothing, whatever other registers were written or drawn with in between.
void CommandProcessor::record(List& list, Op op, std::array<uint32_t, 256>& last) {
    if (op.kind == Op::bp || op.kind == Op::color) { auto& before = last[op.reg]; if (before && list.ops[before - 1].value == op.value && list.ops[before - 1].count == op.count) return; before = uint32_t(list.ops.size() + 1); }
    list.ops.push_back(op);
}
// A list that was read before and has not changed. If a vertex format is another one now, the rest is read again: where a primitive ends depends on it.
void CommandProcessor::replay(std::span<const std::byte> bytes, List& list) {
    for (size_t i = 0; i < list.ops.size(); ++i) {
        const Op op = list.ops[i];
        switch (op.kind) {
        case Op::bp: { const uint32_t before = bp_[op.reg], after = (before & ~op.more) | op.value; if (before != after) { bp_[op.reg] = after; bp_changed(op.reg); } break; }
        case Op::color: bp_[op.reg] = op.value; color(op.reg, op.value & 0x800000, std::bit_cast<float>(list.words[op.more]), std::bit_cast<float>(list.words[op.more + 1])); break;
        case Op::special: mask_ = op.more; bp(op.value); break;
        case Op::cp: cp(op.reg, op.value); break;
        case Op::xf: xf<false>(op.value, op.count, &list.words[op.more]); break;
        case Op::indexed: indexed(op.value, op.reg); break;
        case Op::run: {
            auto& kept = list.runs[op.value]; if (draw_kept(kept, list, bytes)) break;
            const size_t end = kept.end, next = run(bytes, kept.begin, &list);
            if (next != end) { list.parsed = false; list.ops.resize(i + 1); walk(bytes, &list, next); return; }
        }
        }
    }
}
size_t CommandProcessor::walk(std::span<const std::byte> bytes, List* list, size_t from) {
    const std::byte* const data = bytes.data(); const size_t end = bytes.size(); size_t p = from;
    // A list is recorded while it is read, unless a mask was left for its first register.
    const bool recording = list && mask_ == 0xFFFFFF; if (recording && !from) { list->ops.clear(); list->words.clear(); }
    std::array<uint32_t, 256> last; if (recording) last.fill(0);
    while (p < end) {
        const size_t start = p;
        bool whole = true;
        const auto need = [&](size_t size) { if (end - p >= size) return true; if (list) throw Error(ErrorCode::truncated, uint32_t(p), size, end - p); whole = false; return false; };
        const auto op = std::to_integer<uint8_t>(data[p]);
        if (op & 0x80) {
            p = run(bytes, p, list); if (p == start) return p;
            if (recording) { const auto kept = std::find_if(list->runs.begin(), list->runs.end(), [&](const Run& r) { return r.begin == start; }); record(*list, {Op::run, 0, 0, uint32_t(kept - list->runs.begin())}, last); }
            continue;
        }
        ++p;
        if (op == 0) { for (uint32_t four; end - p >= 4 && (std::memcpy(&four, data + p, 4), !four);) p += 4; while (p < end && data[p] == std::byte{}) ++p; continue; }
        if (op == 0x44 || op == 0x48) continue;
        if (op == 0x61) {
            if (!need(4)) return start;
            const uint32_t word = be32(data + p), reg = word >> 24, mask = mask_; p += 4;
            bp(word);
            if (recording && reg != 0xFE) {
                if (reg == 0x52 || reg == 0x65 || reg == 0x66) record(*list, {Op::special, uint8_t(reg), 0, word, mask}, last);
                else if (reg >= kColorRegister && reg <= 0xE7) {
                    if (mask == 0xFFFFFF) { const uint32_t at = uint32_t(list->words.size()); const size_t before = list->ops.size(); record(*list, {Op::color, uint8_t(reg), 0, word & 0xFFFFFF, at}, last);
                        if (list->ops.size() != before) { list->words.push_back(std::bit_cast<uint32_t>(signed_color(word))); list->words.push_back(std::bit_cast<uint32_t>(signed_color((word & 0xFFFFFF) >> 12))); } }
                    else record(*list, {Op::special, uint8_t(reg), 0, word, mask}, last), last[reg] = 0;
                } else if (mask == 0xFFFFFF) record(*list, {Op::bp, uint8_t(reg), 0, word & mask, mask}, last);
                else record(*list, {Op::bp, uint8_t(reg), uint16_t(1), word & mask, mask}, last), last[reg] = 0;   // part of a register: never left out
            }
        } else if (op == 0x08) {
            if (!need(5)) return start;
            const uint8_t reg = std::to_integer<uint8_t>(data[p]); const uint32_t value = be32(data + p + 1); p += 5; cp(reg, value); if (recording) record(*list, {Op::cp, reg, 0, value}, last);
        } else if (op == 0x10) {
            if (!need(4)) return start;
            const uint32_t head = be32(data + p), count = (head >> 16) + 1; p += 4;
            if (!need(count * 4)) return start;
            const std::byte* words = data + p; p += count * 4; xf<true>(head & 0xFFFF, count, words);
            if (recording) { record(*list, {Op::xf, 0, uint16_t(count), head & 0xFFFF, uint32_t(list->words.size())}, last); for (uint32_t i = 0; i < count; ++i) list->words.push_back(be32(words + i * 4)); }
        } else if (op == 0x20 || op == 0x28 || op == 0x30 || op == 0x38) {
            if (!need(4)) return start;
            const uint32_t head = be32(data + p); const uint8_t array = uint8_t(12 + (op - 0x20) / 8); p += 4; indexed(head, array); if (recording) record(*list, {Op::indexed, array, 0, head}, last);
        } else if (op == 0x40) {
            if (!need(8)) return start;
            const uint32_t address = be32(data + p), size = be32(data + p + 4); p += 8; ++stats.lists;
            if (list || in_list_) throw Error(ErrorCode::sequence, address, 0, 1);   // the chip does not nest lists
            const auto commands = memory_.read(address, size); stats.bytes += size;
            if (watch_resets_ != watch_resets) { watch_resets_ = watch_resets; lists_.clear(); }   // the stamps mean nothing any more
            auto& kept = lists_[address]; kept.used = frame_;
            const bool written = kept.size != size || written_since(address, size, kept.stamp);
            // Some lists are made again for every picture (effects, the screen display). Nothing of them is kept, until one of them is called twice with nothing written.
            if (written && kept.changes >= 3) {
                kept.stamp = watch_stamp(); kept.size = size; ++stats.passed;
                if (kept.parsed || !kept.runs.empty()) { kept.parsed = false; kept.runs = {}; kept.ops = {}; kept.words = {}; kept.bytes = {}; }
                struct Inside { bool& on; Inside(bool& flag) : on(flag) { on = true; } ~Inside() { on = false; } } inside(in_list_);
                if (const size_t read = walk(commands, nullptr); read != size) throw Error(ErrorCode::truncated, uint32_t(read), size, read);
                continue;
            }
            if (!written) kept.changes = 0;
            if (written) {   // a mark covers a whole page: the bytes of a short list may be the same
                const uint32_t stamp = watch_stamp();
                if (kept.size != size || !kept.parsed || !same_bytes(kept.bytes, commands)) { ++kept.changes; kept.runs.clear(); kept.parsed = false; kept.size = size; kept.address = address; if (size <= 4096) kept.bytes.assign(commands.begin(), commands.end()); else kept.bytes.clear(); }
                kept.stamp = stamp;
            }
            if (kept.parsed && mask_ == 0xFFFFFF) replay(commands, kept); else walk(commands, &kept);
        } else throw Error(ErrorCode::primitive, uint32_t(p - 1), 0, op);
        if (!whole) return start;
    }
    if (recording) list->parsed = mask_ == 0xFFFFFF;
    return p;
}
}
