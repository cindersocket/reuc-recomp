// renderer/gx_packet_digest.h: the digest depends on what is drawn and not on how the packet is built.
#include "check.h"
#include "gx_packet_digest.h"
#include <functional>

using namespace gx;
namespace {
std::shared_ptr<TexturePixels> texture(uint8_t value) { auto t = std::make_shared<TexturePixels>(); t->levels.push_back({2, 1, {value, 1, 2, 3, 4, 5, 6, 7}}); return t; }
Vertex vertex(float x) { Vertex v; v.position = {x, 2, 3}; v.normal[1] = x; v.texcoord[3] = {x, 5}; return v; }
FramePacket scene(const std::function<void(DrawPacket&)>& change = {}, const std::function<void(FramePacket&)>& change_packet = {}) {
    FramePacket p;
    DrawPacket d; d.primitive = 0x90; d.callsite = 0x80001000; d.vertices = {vertex(1), vertex(2), vertex(3)}; d.indices = {0, 1, 2}; d.texture = texture(9); d.material.stages = 1;
    if (change) change(d);
    p.draws.push_back(std::move(d));
    if (change_packet) change_packet(p);
    return p;
}
FrameDigest digest(const FramePacket& p) { PacketRecorder r; const auto d = r.add(p); CHECK(d); return *d; }
bool same(const FrameDigest& a, const FrameDigest& b) { return digest_line(a) == digest_line(b); }
}
int main() {
    const FrameDigest plain = digest(scene());
    CHECK(same(plain, digest(scene())));   // other addresses, the same picture
    CHECK(same(plain, digest(scene([](DrawPacket& d) { auto m = std::make_shared<MeshBuffers>(); m->vertices = {vertex(3), vertex(7), vertex(1), vertex(2)}; m->indices = {2, 3, 0}; d.vertices.clear(); d.indices.clear(); d.mesh = m; }))));
    CHECK(same(plain, digest(scene([](DrawPacket& d) { d.transforms.edit().position_rows[30][1] = 5; }))));   // a row the draw does not use
    CHECK(same(plain, digest(scene([](DrawPacket& d) { d.state.edit().arrays[9].address = 0x80123456; d.material.stage[7].color = 3; d.vat = 4; }))));
    const auto differs = [&](PacketGroup group, const std::function<void(DrawPacket&)>& change, const std::function<void(FramePacket&)>& packet = {}) {
        const FrameDigest other = digest(scene(change, packet));
        for (size_t g = 0; g < plain.group.size(); ++g) CHECK((other.group[g] != plain.group[g]) == (g == size_t(group)));
    };
    differs(PacketGroup::geometry, [](DrawPacket& d) { d.vertices[1].normal[8] = 1; });
    differs(PacketGroup::geometry, [](DrawPacket& d) { d.vertices[2].texture_matrix[7] = 1; });
    differs(PacketGroup::geometry, [](DrawPacket& d) { std::swap(d.indices[0], d.indices[1]); });
    differs(PacketGroup::geometry, [](DrawPacket& d) { d.vertices[0].position[0] = -d.vertices[0].position[0]; });
    differs(PacketGroup::transforms, [](DrawPacket& d) { d.transforms.edit().position_rows[2][3] = 1; });
    differs(PacketGroup::transforms, [](DrawPacket& d) { d.transforms.edit().projection[3][3] = 1.5f; });
    differs(PacketGroup::transforms, [](DrawPacket& d) { d.texture_bank = std::make_shared<const TextureBank>(); });
    differs(PacketGroup::textures, [](DrawPacket& d) { d.texture = texture(8); });
    differs(PacketGroup::textures, [](DrawPacket& d) { d.texture_maps[6] = texture(9); });
    differs(PacketGroup::textures, [](DrawPacket& d) { d.texture_wrap[7] = 1; });
    differs(PacketGroup::material, [](DrawPacket& d) { d.material.stage[0].konst = 1; });
    differs(PacketGroup::material, [](DrawPacket& d) { d.uniforms.edit().ind_cmd[15] = 1; });
    differs(PacketGroup::material, [](DrawPacket& d) { d.uniforms.edit().lights[7].direction[3] = 1; });
    differs(PacketGroup::state, [](DrawPacket& d) { d.state.edit().cull = 1; });
    differs(PacketGroup::state, [](DrawPacket& d) { d.state.edit().viewport = std::array<float, 6>{0, 0, 640, 480, 0, 1}; });
    differs(PacketGroup::state, [](DrawPacket& d) { d.blend.alpha_write = false; });
    differs(PacketGroup::order, [](DrawPacket& d) { d.callsite = 4; });
    differs(PacketGroup::order, {}, [](FramePacket& p) { p.clear_depth = 1; });
    // two draws the other way round
    const auto two = [](bool swap) { FramePacket p = scene(); DrawPacket d = p.draws.front(); d.vertices[0].position[2] = 8; p.draws.push_back(d); if (swap) std::swap(p.draws[0], p.draws[1]); return digest(p); };
    CHECK(!same(two(false), two(true)));
    // a screen copy is known by its place in the order, and one that is reused for a second copy is another picture
    const auto copies = [](bool again) {
        PacketRecorder r; auto target = std::make_shared<TexturePixels>(); target->gpu_only = true; target->guest_address = 0x100;
        FramePacket p = scene(); p.present = false; p.texture_copy = TextureCopy{{0, 0, 64, 64}, target};
        CHECK(!r.add(p));
        if (again) { FramePacket q; q.present = false; q.texture_copy = TextureCopy{{0, 0, 64, 64}, target}; CHECK(!r.add(q)); }
        const auto d = r.add(scene([&](DrawPacket& x) { x.texture = target; })); CHECK(d); CHECK(d->packets == (again ? 3u : 2u) && d->draws == 2);
        return d->group[size_t(PacketGroup::textures)];
    };
    CHECK(copies(false) == copies(false)); CHECK(copies(false) != copies(true));
    // a recording holds the frames that were asked for
    std::FILE* f = std::tmpfile(); CHECK(f);
    PacketRecorder r; r.record_to(f, 1, 2);
    r.add(scene()); CHECK(std::ftell(f) == 0); r.add(scene()); const long size = std::ftell(f); CHECK(size > 2000); const auto third = r.add(scene()); CHECK(std::ftell(f) == size && third && third->frame == 2);
    std::fclose(f);
    std::printf("test_packet_digest: ok\n");
    return 0;
}
