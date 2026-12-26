// The command processor (renderer/gx_command.h): its geometry against the immediate-mode decoder, a stream cut at any byte, meshes kept from display lists, copies.
#include "check.h"
#include "gx_command.h"
#include "../runtime/gx_write_watch.h"
#include <bit>
#include <random>

namespace {
std::vector<std::byte> ram(1u << 20);
gx::Memory memory() { return {ram, {}, {}}; }
struct Stream {
    std::vector<std::byte> bytes;
    void put(uint32_t value, int size) { for (int i = size - 1; i >= 0; --i) bytes.push_back(std::byte(uint8_t(value >> (i * 8)))); }
    void bp(uint32_t word) { put(0x61, 1); put(word, 4); }
    void cp(uint32_t reg, uint32_t value) { put(8, 1); put(reg, 1); put(value, 4); }
    void xf(uint32_t address, std::initializer_list<uint32_t> words) { put(0x10, 1); put(uint32_t(words.size() - 1) << 16 | address, 4); for (uint32_t w : words) put(w, 4); }
    void list(uint32_t address, uint32_t size) { put(0x40, 1); put(address, 4); put(size, 4); }
};
struct Collect : gx::CommandSink {
    std::vector<gx::DrawPacket> draws; std::vector<gx::CopyCommand> copies;
    void draw(gx::DrawPacket&& d) override { draws.push_back(std::move(d)); }
    void copy(const gx::CopyCommand& c) override { copies.push_back(c); }
};
uint32_t bits(float f) { return std::bit_cast<uint32_t>(f); }
void view(Stream& s) {   // viewport, projection and position matrix 0, as any frame sets them
    s.xf(0x101A, {bits(320), bits(-240), bits(16777215), bits(662), bits(582), bits(16777215)});
    s.xf(0x1020, {bits(1), 0, bits(1), 0, bits(-1), bits(-1), 0});
    s.xf(0, {bits(1), 0, 0, 0, 0, bits(1), 0, 0, 0, 0, bits(1), 0});
}
bool same(const gx::Vertex& a, const gx::Vertex& b) {
    return !std::memcmp(&a.position, &b.position, sizeof a.position) && !std::memcmp(&a.normal, &b.normal, sizeof a.normal) && a.color == b.color
        && !std::memcmp(&a.texcoord, &b.texcoord, sizeof a.texcoord) && a.position_matrix == b.position_matrix && a.texture_matrix == b.texture_matrix;
}
void random_geometry() {
    std::mt19937 random(7);
    for (auto& b : ram) b = std::byte(uint8_t(random()));
    for (int round = 0; round < 400; ++round) {
        Stream s; view(s);
        uint32_t low = random() & 1, high = 0;   // position matrix index
        low |= (1 + random() % 3) << 9; if (random() & 1) low |= (1 + random() % 3) << 11;
        if (random() & 1) low |= (1 + random() % 3) << 13; if (random() & 1) low |= (random() % 4) << 15;
        for (int t = 0; t < 8; ++t) if (random() % 3 == 0) high |= (random() % 4) << (t * 2);
        const uint32_t normals[] = {1, 3, 4};
        uint32_t a = (random() & 1) | (random() % 5) << 1 | (random() % 32) << 4 | normals[random() % 3] << 10 | (random() % 6) << 14 | (random() % 6) << 18 | (random() & 1) << 21 | (random() % 5) << 22 | (random() % 32) << 25 | 1u << 30;
        uint32_t b = (random() & 1) | (random() % 5) << 1 | (random() % 32) << 4 | (random() & 1) << 9 | (random() % 5) << 10 | (random() % 32) << 13 | (random() & 1) << 18 | (random() % 5) << 19 | (random() % 32) << 22 | (random() & 1) << 27 | (random() % 5) << 28;
        uint32_t c = (random() % 32) | (random() & 1) << 5 | (random() % 5) << 6 | (random() % 32) << 9 | (random() & 1) << 14 | (random() % 5) << 15 | (random() % 32) << 18 | (random() & 1) << 23 | (random() % 5) << 24 | (random() % 32) << 27;
        const uint32_t vat = random() % 8;
        s.cp(0x50, low); s.cp(0x60, high); s.cp(0x70 + vat, a); s.cp(0x80 + vat, b); s.cp(0x90 + vat, c);
        gx::State state;   // the arrays alone: the processor's own state gives the rest below
        for (uint32_t i = 0; i < 12; ++i) { state.arrays[i] = {0x1000 + i * 0x100, uint8_t(1 + random() % 15)}; s.cp(0xA0 + i, state.arrays[i].address); s.cp(0xB0 + i, state.arrays[i].stride); }
        const uint8_t kinds[] = {0x80, 0x90, 0x98, 0xA0}; const uint8_t primitive = kinds[random() % 4];
        const uint16_t count = uint16_t(12 * (1 + random() % 4));
        // The first call makes the state, which says how many bytes a vertex has.
        Collect probe; gx::CommandProcessor first(memory(), probe); Stream head = s; head.put(0xB8 | vat, 1); head.put(1, 2); for (int i = 0; i < 129; ++i) head.put(0, 1);
        first.run(head.bytes); CHECK(probe.draws.size() == 1);
        const size_t size = gx::encoded_draw_size(*probe.draws[0].state, primitive, uint8_t(vat), count, 0);
        std::vector<std::byte> data(size); for (auto& x : data) x = std::byte(uint8_t(random()));
        gx::Vertices reference(memory());
        reference.begin(*probe.draws[0].state, primitive, uint8_t(vat), count, 0, 0); reference.write_attribute(0, data);
        const auto expected = reference.take_draw();
        gx::DrawPacket whole; whole.primitive = primitive; gx::decode_draw(whole, gx::VertexLayout(*probe.draws[0].state, uint8_t(vat), 0), memory(), count, data);
        CHECK(whole.indices == expected.indices && whole.vertices.size() == expected.vertices.size());
        s.put(primitive | vat, 1); s.put(count, 2); s.bytes.insert(s.bytes.end(), data.begin(), data.end());
        s.put(primitive | vat, 1); s.put(count, 2); s.bytes.insert(s.bytes.end(), data.begin(), data.end());   // the same again: one mesh
        Collect got; gx::CommandProcessor processor(memory(), got); CHECK(processor.run(s.bytes) == s.bytes.size());
        CHECK(got.draws.size() == 1);
        const auto& mesh = *got.draws[0].mesh; CHECK(mesh.vertices.size() == 2u * count && mesh.indices.size() == 2 * expected.indices.size());
        for (size_t i = 0; i < mesh.vertices.size(); ++i) CHECK(same(mesh.vertices[i], expected.vertices[i % count]) && same(whole.vertices[i % count], expected.vertices[i % count]));
        for (size_t i = 0; i < mesh.indices.size(); ++i) CHECK(mesh.indices[i] == expected.indices[i % expected.indices.size()] + (i < expected.indices.size() ? 0 : count));
    }
}
Stream scene() {
    Stream s; view(s);
    s.cp(0x50, 1u << 9 | 1u << 13); s.cp(0x70, 1 | 4 << 1 | 5 << 14);   // XYZ floats, RGBA8
    s.bp(0x00000000 | 0 << 10); s.bp(0xC008F8AF); s.bp(0xFE000F00); s.bp(0x40FFFFFF); s.bp(0xE0123456); s.bp(0xE0923456); s.bp(0x41000018);
    for (int quad = 0; quad < 3; ++quad) {
        s.put(0x80, 1); s.put(4, 2); for (int i = 0; i < 4; ++i) { for (int k = 0; k < 3; ++k) s.put(bits(float(quad * 10 + i + k)), 4); s.put(0x01020304u * uint32_t(i + 1), 4); }
        s.xf(0x100C, {0x11223344u + uint32_t(quad), 0xFFFFFFFF});
    }
    s.bp(0x49000000); s.bp(0x4A000000 | 63 | 31 << 10); s.bp(0x4B000000 | 0x2000 >> 5); s.bp(0x4F00FF10); s.bp(0x50002030); s.bp(0x51FFFFFF); s.bp(0x52000000 | 6 << 4 | 0x800);
    return s;
}
void cut_anywhere() {
    const Stream s = scene();
    Collect whole; gx::CommandProcessor a(memory(), whole); CHECK(a.run(s.bytes) == s.bytes.size());
    CHECK(whole.draws.size() == 3 && whole.copies.size() == 1);
    CHECK(((*whole.draws[0].uniforms).pixel[1]) == 0);   // 0x40 was written through a mask that leaves the low bits alone
    CHECK((*whole.draws[1].uniforms).materials[0][3] == 0x44 / 255.f && whole.draws[0].uniforms.block() != whole.draws[1].uniforms.block());
    const auto& copy = whole.copies[0];
    CHECK(copy.clear && !copy.present && copy.address == 0x2000 && copy.target && copy.target->levels[0].width == 64 && copy.target->levels[0].height == 32);
    CHECK((copy.clear_color == std::array<uint8_t, 4>{0x10, 0x20, 0x30, 0xFF}));
    for (size_t cut = 0; cut <= s.bytes.size(); ++cut) {
        Collect parts; gx::CommandProcessor b(memory(), parts);
        const std::span<const std::byte> bytes(s.bytes);
        const size_t read = b.run(bytes.first(cut)); CHECK(read <= cut);
        CHECK(read + b.run(bytes.subspan(read)) == bytes.size());
        CHECK(parts.draws.size() == 3 && parts.copies.size() == 1);
        for (size_t i = 0; i < 3; ++i) {
            const auto &x = whole.draws[i], &y = parts.draws[i];
            CHECK(x.mesh->indices == y.mesh->indices && same(x.mesh->vertices[3], y.mesh->vertices[3]) && !std::memcmp(&*x.uniforms, &*y.uniforms, sizeof(gx::DrawUniform)));
        }
    }
}
void kept_lists() {
    // A list at 0x8000 draws a triangle from an array at 0x10000 (another page).
    Stream list; list.bp(0x41000018); list.put(0x90, 1); list.put(3, 2); for (uint32_t i : {0u, 1u, 2u}) list.put(i, 1); list.put(0, 1);
    std::copy(list.bytes.begin(), list.bytes.end(), ram.begin() + 0x8000);
    const auto store = [](uint32_t address, uint32_t value) { for (int i = 0; i < 4; ++i) ram[address + uint32_t(i)] = std::byte(uint8_t(value >> (24 - i * 8))); gx::note_device_write(address, 4); };
    for (uint32_t i = 0; i < 9; ++i) store(0x10000 + i * 4, bits(float(i)));
    Collect got; gx::CommandProcessor p(memory(), got);
    Stream s; view(s); s.cp(0x50, 2u << 9); s.cp(0x70, 1 | 4 << 1); s.cp(0xA0, 0x10000); s.cp(0xB0, 12); s.list(0x8000, uint32_t(list.bytes.size())); p.run(s.bytes);
    Stream again; again.list(0x8000, uint32_t(list.bytes.size()));
    p.run(again.bytes); CHECK(got.draws.size() == 2 && got.draws[0].mesh == got.draws[1].mesh);
    store(0x10000, bits(50)); p.run(again.bytes); CHECK(got.draws[2].mesh != got.draws[1].mesh && got.draws[2].mesh->vertices[0].position[0] == 50 && got.draws[1].mesh->vertices[0].position[0] == 0);
    p.run(again.bytes); CHECK(got.draws[3].mesh == got.draws[2].mesh);
    Stream moved; moved.cp(0xA0, 0x10004); moved.list(0x8000, uint32_t(list.bytes.size())); p.run(moved.bytes); CHECK(got.draws[4].mesh->vertices[0].position[0] == 1);   // the same list with another array
    ram[0x8000 + 8] = std::byte{2}; gx::note_device_write(0x8008, 1); p.run(again.bytes); CHECK(got.draws[5].mesh->vertices[0].position[0] == 7);   // the list itself changed
    CHECK(p.stats.kept == 2 && p.stats.lists == 6);
}
// Lists of random triangles under random matrices, projections and colors, played with everything drawn and with the kept meshes outside the picture left out: a draw
// that is there is the same draw, with all that was set while others were left out, and one that is missing has every corner beyond one side.
void outside_the_picture() {
    std::mt19937 random(11); const auto number = [&](float reach) { return (float(random() % 20001) / 10000 - 1) * reach; };
    std::vector<Stream> pictures;
    for (uint32_t list = 0; list < 16; ++list) {   // bytes: a matrix row, three coordinates each
        Stream l; l.put(0x90, 1); l.put(6, 2); const bool two = list & 1; const float x = number(5), y = number(5), z = number(5), wide = 0.2f + float(list);
        for (int i = 0; i < 6; ++i) { l.put(two && i > 2 ? 3 : 0, 1); for (const float at : {x, y, z}) l.put(bits(at + number(wide)), 4); }
        const uint32_t address = 0x20000 + list * 0x400; std::copy(l.bytes.begin(), l.bytes.end(), ram.begin() + address); gx::note_device_write(address, uint32_t(l.bytes.size()));
    }
    for (int picture = 0; picture < 400; ++picture) {
        Stream s; view(s); s.cp(0x50, 1 | 1u << 9); s.cp(0x70, 1 | 4 << 1);
        for (uint32_t list = 0; list < 16; ++list) {
            if (random() % 4 == 0) { const bool flat = random() % 5 == 0; s.xf(0x1020, {bits(0.5f + std::abs(number(3))), bits(number(0.3f)), bits(0.5f + std::abs(number(3))), bits(number(0.3f)), bits(-1), bits(-1), flat}); }
            if (random() % 4 == 0) s.xf(0x100C, {random(), random()});
            if (random() % 4 == 0) s.bp(0xE0000000 | (random() & 0x7FF7FF));
            for (uint32_t row : {0u, 12u}) if (random() % 3) s.xf(row, {bits(number(2)), bits(number(2)), bits(number(2)), bits(number(30)), bits(number(2)), bits(number(2)), bits(number(2)), bits(number(30)), bits(number(2)), bits(number(2)), bits(number(2)), bits(number(30) - 15)});
            s.list(0x20000 + list * 0x400, 3 + 6 * 13);
        }
        pictures.push_back(std::move(s));
    }
    Collect all, some; uint64_t outside = 0;
    for (const auto& [mode, to] : {std::pair{"0", &all}, {"1", &some}}) { setenv("UC_GX_CLIP", mode, 1); gx::CommandProcessor p(memory(), *to); std::mt19937 again(5);
        for (const auto& s : pictures) { if (again() % 3 == 0) gx::note_device_write(0x20000 + again() % 16 * 0x400, 81); p.run(s.bytes); }   // a list that was written has to be read anew, also one beside the picture
        outside = p.stats.outside; }
    unsetenv("UC_GX_CLIP");
    CHECK(all.draws.size() == 400 * 16 && some.draws.size() + outside == all.draws.size() && outside > 1000 && some.draws.size() > 1000);
    const auto equal = [](const gx::DrawPacket& a, const gx::DrawPacket& b) {
        return a.mesh->indices == b.mesh->indices && std::equal(a.mesh->vertices.begin(), a.mesh->vertices.end(), b.mesh->vertices.begin(), b.mesh->vertices.end(), same) && !std::memcmp(&*a.uniforms, &*b.uniforms, sizeof(gx::DrawUniform))
            && a.transforms->position_rows == b.transforms->position_rows && a.transforms->projection == b.transforms->projection && a.transforms->current == b.transforms->current;
    };
    size_t next = 0;
    for (const auto& d : all.draws) { if (next < some.draws.size() && equal(d, some.draws[next])) { ++next; continue; } CHECK(gx::beyond_side(d.mesh->vertices, *d.transforms, true, 15)); }
    CHECK(next == some.draws.size());
}
// Lists that are written again at random, some in every picture and some hardly ever: the draws are those of a processor that has never seen a list before.
void changing_lists() {
    std::mt19937 random(23); Collect kept, fresh; gx::CommandProcessor p(memory(), kept); std::array<uint32_t, 8> size{};
    for (int picture = 0; picture < 3000; ++picture) {
        Stream s; view(s); s.cp(0x50, 1u << 9); s.cp(0x70, 1 | 4 << 1);
        for (uint32_t i = 0; i < 8; ++i) {
            const uint32_t address = 0x40000 + i * 0x2000; const bool busy = (picture / 40 + int(i)) % 3 == 0;   // each list has its busy times
            if (!size[i] || (busy ? random() % 8 != 0 : random() % 64 == 0)) {
                Stream l; for (uint32_t n = 1 + random() % 3; n; --n) { l.bp(0xE0000000 | (random() & 0x7FF7FF)); l.xf(0x100C, {random() % 3}); l.put(0x90, 1); l.put(3, 2); for (int k = 0; k < 9; ++k) l.put(bits(float(random() % 100)), 4); }
                std::copy(l.bytes.begin(), l.bytes.end(), ram.begin() + address); size[i] = uint32_t(l.bytes.size()); gx::note_device_write(address, size[i]);
            }
            for (uint32_t calls = random() % 8 ? 1 : random() % 3; calls; --calls) s.list(address, size[i]);
        }
        kept.draws.clear(); fresh.draws.clear(); p.run(s.bytes);
        gx::CommandProcessor q(memory(), fresh); q.run(s.bytes);
        CHECK(kept.draws.size() == fresh.draws.size());
        for (size_t i = 0; i < kept.draws.size(); ++i) { const auto &a = kept.draws[i], &b = fresh.draws[i]; CHECK(a.mesh->indices == b.mesh->indices && std::equal(a.mesh->vertices.begin(), a.mesh->vertices.end(), b.mesh->vertices.begin(), b.mesh->vertices.end(), same) && a.uniforms->materials[0] == b.uniforms->materials[0]); }
    }
    CHECK(p.stats.passed > 1000 && p.stats.kept > 1000);
}
}
int main() { random_geometry(); cut_anywhere(); kept_lists(); outside_the_picture(); changing_lists(); return 0; }
