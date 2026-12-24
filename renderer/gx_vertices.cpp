#include "gx_vertices.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

namespace gx {
namespace {
std::string describe(ErrorCode code, uint32_t address, size_t expected, size_t received) {
    char text[160];
    std::snprintf(text, sizeof(text), "GX error %u at %08X: expected %zu, received %zu", unsigned(code), address, expected, received);
    return text;
}
size_t scalar_size(Type type) {
    switch (type) {
    case Type::u8: case Type::s8: return 1;
    case Type::u16: case Type::s16: return 2;
    case Type::f32: return 4;
    }
    return 0;
}
size_t color_size(Color color) {
    switch (color) {
    case Color::rgb565: case Color::rgba4: return 2;
    case Color::rgb8: case Color::rgba6: return 3;
    case Color::rgbx8: case Color::rgba8: return 4;
    }
    return 0;
}
size_t data_size(size_t attr, const Format& fmt) {
    if (attr < 9) return 1;
    if (attr == 11 || attr == 12) return color_size(fmt.color);
    return scalar_size(fmt.type) * fmt.components;
}
uint32_t be(std::span<const std::byte> data) {
    uint32_t value = 0;
    for (auto b : data) value = (value << 8) | std::to_integer<uint8_t>(b);
    return value;
}
// 2^-fraction for the fixed-point formats (the fraction field has five bits): exact in a float, so value * scale is what ldexp(value, -fraction) gives.
constexpr std::array<float, 32> kFractionScale = [] { std::array<float, 32> table{}; for (unsigned i = 0; i < 32; ++i) table[i] = std::bit_cast<float>(uint32_t(127 - i) << 23); return table; }();
float scalar(const std::byte* data, Type type, float scale) {
    const auto* p = reinterpret_cast<const uint8_t*>(data);
    switch (type) {
    case Type::u8: return float(uint32_t(p[0])) * scale;
    case Type::u16: return float(uint32_t(p[0]) << 8 | p[1]) * scale;
    case Type::s8: return float(std::bit_cast<int8_t>(p[0])) * scale;
    case Type::s16: return float(std::bit_cast<int16_t>(uint16_t(p[0] << 8 | p[1]))) * scale;
    case Type::f32: return std::bit_cast<float>(uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]);
    }
    return 0;
}
uint8_t expand(uint32_t value, unsigned bits) {
    return uint8_t((value << (8 - bits)) | (value >> (2 * bits - 8)));
}
std::array<uint8_t, 4> color(std::span<const std::byte> data, Color fmt) {
    uint32_t v = be(data);
    switch (fmt) {
    case Color::rgb565: return {expand((v >> 11) & 31, 5), expand((v >> 5) & 63, 6), expand(v & 31, 5), 255};
    case Color::rgb8: return {uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v), 255};
    case Color::rgbx8: return {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), 255};
    case Color::rgba4: return {expand(v >> 12, 4), expand((v >> 8) & 15, 4), expand((v >> 4) & 15, 4), expand(v & 15, 4)};
    case Color::rgba6: return {expand((v >> 18) & 63, 6), expand((v >> 12) & 63, 6), expand((v >> 6) & 63, 6), expand(v & 63, 6)};
    case Color::rgba8: return {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
    }
    return {};
}
// The triangles (lines, points) of a primitive whose vertices start at `first`.
void indices(std::vector<uint32_t>& out, uint8_t primitive, uint32_t first, uint32_t n) {
    const size_t count=primitive==0x80 ? size_t(n)/4*6 :
        (primitive==0x98 || primitive==0xA0) ? size_t(n>2 ? n-2 : 0)*3 :
        primitive==0xB0 ? size_t(n ? n-1 : 0)*2 : n;
    const size_t before=out.size();
    out.resize(before+count);
    uint32_t* to=out.data()+before;
    const auto tri=[&](uint32_t a,uint32_t b,uint32_t c) { to[0]=first+a; to[1]=first+b; to[2]=first+c; to+=3; };
    switch (primitive) {
    case 0x80: for (uint32_t i = 0; i + 4 <= n; i += 4) { tri(i, i + 1, i + 2); tri(i, i + 2, i + 3); } break;
    case 0x98: for (uint32_t i = 2; i < n; ++i) { if (i & 1) tri(i - 1, i - 2, i); else tri(i - 2, i - 1, i); } break;
    case 0xA0: for (uint32_t i = 2; i < n; ++i) tri(0, i - 1, i); break;
    case 0xB0: for (uint32_t i = 1; i < n; ++i) { *to++=first+i-1; *to++=first+i; } break;
    default: for (uint32_t i = 0; i < n; ++i) *to++=first+i; break;
    }
}
void indices(DrawPacket& draw) { indices(draw.indices, draw.primitive, 0, uint32_t(draw.vertices.size())); }
}

Error::Error(ErrorCode code, uint32_t address, size_t expected, size_t received)
    : std::runtime_error(describe(code, address, expected, received)), code(code), address(address), expected(expected), received(received) {}

std::span<const std::byte> Memory::read(uint32_t address, size_t size) const {
    uint32_t alias = address >> 28;
    if (alias != 0 && alias != 1 && alias != 8 && alias != 9 && alias != 12 && alias != 13 && alias != 14)
        throw Error(ErrorCode::array_bounds, address, size, 0);
    uint32_t physical = address & 0x3FFFFFFF;
    std::span<const std::byte> region;
    uint32_t base = 0;
    if (physical < 0x10000000) region = mem1;
    else if (physical < 0x20000000) { region = mem2; base = 0x10000000; }
    else if (physical < 0x20004000) { region = locked_cache; base = 0x20000000; }
    size_t offset = physical - base;
    if (offset > region.size() || size > region.size() - offset)
        throw Error(ErrorCode::array_bounds, address, size, offset > region.size() ? 0 : region.size() - offset);
#ifdef UC_GX_TAP
    if (log) log->push_back({address, size});
#endif
    return region.subspan(offset, size);
}

static size_t encoded_vertex_size(const State& state, uint8_t vat, uint32_t callsite) {
    if (vat >= 8) throw Error(ErrorCode::layout, callsite, 8, vat);
    if (state.descriptors[9] == Mode::none) throw Error(ErrorCode::layout, callsite, 9, 0);
    size_t vertex_size = 0;
    for (size_t a = 0; a < state.descriptors.size(); ++a) {
        Mode mode = state.descriptors[a];
        if (mode == Mode::none) continue;
        const Format& fmt = state.formats[vat][a];
        bool format_ok = true;
        if (a < 9) format_ok = mode == Mode::direct;
        else if (a == 11 || a == 12) format_ok = color_size(fmt.color) != 0;
        else {
            format_ok = scalar_size(fmt.type) != 0 && fmt.fraction <= 31;
            if (a == 9) format_ok &= fmt.components == 2 || fmt.components == 3;
            else if (a == 10) format_ok &= (fmt.components == 3 || fmt.components == 9) && (fmt.type == Type::s8 || fmt.type == Type::s16 || fmt.type == Type::f32);
            else format_ok &= fmt.components == 1 || fmt.components == 2;
        }
        // shortcut: NBT3 array offsets need DOL/resource evidence before enabling this format.
        if (fmt.normal_index3) format_ok = false;
        if (!format_ok) throw Error(ErrorCode::layout, callsite, a, fmt.components);
        switch (mode) {
        case Mode::direct: vertex_size += data_size(a, fmt); break;
        case Mode::index8: vertex_size += fmt.normal_index3 ? 3 : 1; break;
        case Mode::index16: vertex_size += fmt.normal_index3 ? 6 : 2; break;
        default: throw Error(ErrorCode::layout, callsite, a, unsigned(mode));
        }
    }
    return vertex_size;
}

static void check_count(uint8_t primitive, uint16_t count, uint32_t callsite) {
    bool valid = false;
    switch (primitive) {
    case 0x80: valid = count >= 4 && count % 4 == 0; break;
    case 0x90: valid = count >= 3 && count % 3 == 0; break;
    case 0x98: case 0xA0: valid = count >= 3; break;
    case 0xA8: valid = count >= 2 && count % 2 == 0; break;
    case 0xB0: valid = count >= 2; break;
    case 0xB8: valid = count >= 1; break;
    }
    if (!valid) throw Error(ErrorCode::primitive, callsite, primitive, count);
}
size_t encoded_draw_size(const State& state,uint8_t primitive,uint8_t vat,uint16_t count,uint32_t callsite) {
    check_count(primitive, count, callsite);
    return encoded_vertex_size(state,vat,callsite)*count;
}

void Vertices::begin(const Shared<State>& state, uint8_t primitive, uint8_t vat, uint16_t count, uint32_t producer, uint32_t callsite, bool discard) {
    if (active_ || ready_) throw Error(ErrorCode::sequence, callsite, 0, count);
    check_count(primitive,count,callsite);
    layout_=VertexLayout(*state,vat,callsite);
    const size_t vertex_size=layout_.size;
    if(vertex_size>vertex_bytes_.size()) throw Error(ErrorCode::layout,callsite,vertex_bytes_.size(),vertex_size);
    draw_ = {callsite, primitive, vat, state, {}, {}};
    discard_=discard; decoded_=0;
    if(!discard_)draw_.vertices.reserve(count);
    vertex_size_ = vertex_size; count_ = count; producer_ = producer;
    vertex_bytes_used_=0;
    sources_={};
    active_ = true;
}

VertexLayout::VertexLayout(const State& state, uint8_t vat, uint32_t callsite) {
    size = uint32_t(encoded_vertex_size(state, vat, callsite));
    for (size_t a = 0; a < state.descriptors.size(); ++a) {
        if (state.descriptors[a] == Mode::none) continue;
        const Format& fmt = state.formats[vat][a];
        Attribute& out = attributes[count++];
        out.index = uint8_t(a); out.mode = state.descriptors[a]; out.size = uint8_t(data_size(a, fmt)); out.type = fmt.type; out.color = fmt.color;
        if (a >= 9 && a != 11 && a != 12) {
            const uint8_t fraction = a == 10 ? (fmt.type == Type::s8 ? 6 : fmt.type == Type::s16 ? 14 : 0) : fmt.fraction;
            out.width = uint8_t(scalar_size(fmt.type)); out.components = fmt.components; out.scale = kFractionScale[fraction & 31];
        }
        if (a >= 9) out.array = state.arrays[a - 9];
    }
}
namespace {
// Decodes one vertex. `vertex` null: only the checks (a replay still validates every indexed address; decoded values only serve rendering).
// `source(array, address, size)` sees every indexed read.
template<class Source>
void decode_vertex(const VertexLayout& layout, const Memory& memory, const std::byte* data, Vertex* vertex, Source&& source) {
    for (size_t i = 0; i < layout.count; ++i) {
        const auto& in = layout.attributes[i];
        const std::byte* attr = data;
        if (in.mode == Mode::direct) data += in.size;
        else {
            uint32_t index = std::to_integer<uint32_t>(*data++);
            if (in.mode == Mode::index16) index = index << 8 | std::to_integer<uint32_t>(*data++);
            const uint64_t address = uint64_t(in.array.address) + uint64_t(index) * in.array.stride;
            if (!in.array.address || !in.array.stride || address > std::numeric_limits<uint32_t>::max())
                throw Error(ErrorCode::array_bounds, in.array.address, in.size, in.array.stride);
            attr = memory.read(uint32_t(address), in.size).data();
            source(in.index - 9u, uint32_t(address), size_t(in.size));
        }
        if (!vertex) continue;
        if (in.index == 0) vertex->position_matrix = std::to_integer<uint8_t>(*attr);
        else if (in.index < 9) vertex->texture_matrix[in.index - 1] = std::to_integer<uint8_t>(*attr);
        else if (in.index == 11 || in.index == 12) vertex->color[in.index - 11] = color({attr, in.size}, in.color);
        else {
            float* out = in.index == 9 ? vertex->position.data() : in.index == 10 ? vertex->normal.data() : vertex->texcoord[in.index - 13].data();
            for (size_t c = 0; c < in.components; ++c) out[c] = scalar(attr + c * in.width, in.type, in.scale);
        }
    }
}
}

void decode_draw(DrawPacket& draw, const VertexLayout& layout, const Memory& memory, uint16_t count, std::span<const std::byte> bytes) {
    if (bytes.size() != size_t(layout.size) * count) throw Error(ErrorCode::truncated, draw.callsite, size_t(layout.size) * count, bytes.size());
    draw.vertices.resize(count);
    for (size_t i = 0; i < count; ++i) decode_vertex(layout, memory, bytes.data() + i * layout.size, &draw.vertices[i], [](size_t, uint32_t, size_t) {});
    indices(draw);
}

void decode_primitive(MeshBuffers& mesh, uint8_t primitive, const VertexLayout& layout, const Memory& memory, uint16_t count, std::span<const std::byte> bytes, MeshSources* sources) {
    check_count(primitive, count, 0);
    if (bytes.size() != size_t(layout.size) * count) throw Error(ErrorCode::truncated, 0, size_t(layout.size) * count, bytes.size());
    const size_t first = mesh.vertices.size();
    mesh.vertices.resize(first + count);
    for (size_t i = 0; i < count; ++i) decode_vertex(layout, memory, bytes.data() + i * layout.size, &mesh.vertices[first + i], [&](size_t array, uint32_t address, size_t size) {
        if (!sources) return;
        auto& range = (*sources)[array];
        if (!range.size) { range = {address, size}; return; }
        const uint64_t end = std::max(uint64_t(range.address) + range.size, uint64_t(address) + size); range.address = std::min(range.address, address); range.size = size_t(end - range.address);
    });
    indices(mesh.indices, primitive, uint32_t(first), count);
}

void Vertices::decode(std::span<const std::byte> data) {
    Vertex vertex;
    decode_vertex(layout_, memory_, data.data(), discard_ ? nullptr : &vertex, [&](size_t array, uint32_t address, size_t size) {
        if (!collect_sources_) return;
        auto& range = sources_[array];
        const auto begin = range ? std::min(range->address, address) : address;
        const auto end = range ? std::max(uint64_t(range->address) + range->size, uint64_t(address) + size) : uint64_t(address) + size;
        range = SourceRange{begin, size_t(end - begin)};
    });
    if (!discard_) draw_.vertices.push_back(vertex);
    ++decoded_;
}

void Vertices::write_attribute(uint32_t producer, std::span<const std::byte> bytes) {
    if (!active_) throw Error(ErrorCode::sequence, draw_.callsite, 0, bytes.size());
    if (producer != producer_) throw Error(ErrorCode::producer, draw_.callsite, producer_, producer);
    size_t remaining = (count_ - decoded_) * vertex_size_ - vertex_bytes_used_;
    if (bytes.size() > remaining) throw Error(ErrorCode::truncated, draw_.callsite, remaining, bytes.size());
    while (!bytes.empty()) {
        if (!vertex_bytes_used_ && bytes.size() >= vertex_size_) {
            decode(bytes.first(vertex_size_));
            bytes = bytes.subspan(vertex_size_);
            continue;
        }
        size_t n = std::min(bytes.size(), vertex_size_ - vertex_bytes_used_);
        std::memcpy(vertex_bytes_.data()+vertex_bytes_used_,bytes.data(),n);
        vertex_bytes_used_+=n;
        bytes = bytes.subspan(n);
        if (vertex_bytes_used_ == vertex_size_) {
            decode(std::span(vertex_bytes_).first(vertex_bytes_used_));
            vertex_bytes_used_=0;
        }
    }
    if (decoded_ == count_) { if(!discard_)indices(draw_); active_ = false; ready_ = true; }
}

DrawPacket Vertices::take_draw() {
    if (!ready_) { finish(); throw Error(ErrorCode::sequence, draw_.callsite, count_, decoded_); }
    ready_ = false;
    return std::move(draw_);
}
void Vertices::finish() const {
    if (active_) throw Error(ErrorCode::truncated, draw_.callsite, count_ * vertex_size_, decoded_ * vertex_size_ + vertex_bytes_used_);
}

} // namespace gx
