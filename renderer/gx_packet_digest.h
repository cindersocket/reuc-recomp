#pragma once
// What a renderer sees of a frame packet, field by field and without anything that depends on how the packet is built: no host pointers, no padding, geometry in the
// order the indices give it, only the matrix rows a draw uses, textures by their contents, screen copies by their order. Two builds that draw the same picture give the
// same fields. One list of fields (describe_packet) serves the digest and the recording that tools/packet_compare reads.
#include "gx_packets.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>

namespace gx {
enum class PacketField : uint8_t {
    packet, clear, source, copy, prompt,                                              // of a packet
    draw, vertex_float, vertex_byte, projection, position_row, normal_row, fixed,     // of a draw
    texture, texture_wrap, material, registers, konst, tex_rows, tex_gens, tex_posts, post_rows, pixel, lights, colors, channels, fog, indirect, ind_cmd, texture_bank,
    blend, reticle, aim, count
};
const char* packet_field_name(PacketField field);
// The groups a digest is kept for: enough to tell where two runs part.
enum class PacketGroup : uint8_t { order, geometry, transforms, textures, material, state, count };
PacketGroup packet_group(PacketField field);

class PacketVisitor {
public:
    virtual ~PacketVisitor() = default;
    virtual void floats(PacketField field, const float* values, size_t count) = 0;
    virtual void words(PacketField field, const uint32_t* values, size_t count) = 0;
};

// Names a texture by its contents, and a screen copy by its number in the order of the copies. Keeps no texture alive.
class TextureNames {
public:
    uint64_t name(const std::shared_ptr<const TexturePixels>& texture);
    uint64_t copy(const std::shared_ptr<const TexturePixels>& target);
private:
    struct Entry { std::weak_ptr<const TexturePixels> texture; uint64_t name = 0; };
    std::unordered_map<const TexturePixels*, Entry> names_;
    uint64_t copies_ = 0;
};
void describe_packet(const FramePacket& packet, TextureNames& names, PacketVisitor& visitor);

struct FrameDigest {
    uint64_t frame = 0;      // presenting packets so far
    uint32_t packets = 0, draws = 0;
    std::array<uint64_t, size_t(PacketGroup::count)> group{};
};
std::string digest_line(const FrameDigest& digest);

// Takes the packets in order; reports each finished frame, and records the fields of the frames in [from, to) to a file.
class PacketRecorder {
public:
    PacketRecorder();
    ~PacketRecorder();
    void record_to(std::FILE* file, uint64_t from, uint64_t to) { file_ = file; from_ = from; to_ = to; }   // the file stays the caller's
    std::optional<FrameDigest> add(const FramePacket& packet);
private:
    struct Sink;
    std::unique_ptr<Sink> sink_;
    TextureNames names_;
    FrameDigest digest_;
    std::FILE* file_ = nullptr;
    uint64_t from_ = 0, to_ = 0;
};
// A recording: this header, then records of a field (one byte), 0 for floats or 1 for words (one byte), two zero bytes, a count and that many 32-bit values (little endian).
constexpr char kPacketRecording[8] = {'U', 'C', 'P', 'K', 'T', '0', '0', '1'};
struct PacketRecordHead { uint8_t field, words, zero[2]; uint32_t count; };
static_assert(sizeof(PacketRecordHead) == 8);
}
