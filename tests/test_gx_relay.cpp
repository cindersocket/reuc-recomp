// runtime/gx_relay.h: random draws, given to a sink directly and through the relay. The sink takes from each draw what a renderer may read, and both must have got the same.
#include "check.h"
#include "gx_relay.h"
#include <cstdio>
#include <random>
#include <vector>

namespace {
struct Digest final : uc::GxDirect {
    std::vector<uint64_t> seen; int slow = 0, fail_at = -1;
    static void mix(uint64_t& h, const void* data, size_t size) { const auto* p = static_cast<const uint8_t*>(data); for (size_t i = 0; i < size; ++i) h = (h ^ p[i]) * 0x100000001B3ull; }
    template <class T> static void mix(uint64_t& h, const T& value) { static_assert(std::is_trivially_copyable_v<T>); mix(h, &value, sizeof value); }
    void draw(const gx::CurrentDraw& d) override {
        if (int(seen.size()) == fail_at) throw std::runtime_error("the renderer failed");
        uint64_t h = 1; const auto& s = d.state; const auto& t = d.transforms; const auto& u = d.uniforms; const bool indexed = s.descriptors[0] != gx::Mode::none; const uint32_t row = t.current & 63;
        mix(h, d.primitive); mix(h, d.mesh.get()); mix(h, s.cull); mix(h, s.descriptors); mix(h, s.viewport.has_value()); if (s.viewport) mix(h, *s.viewport); mix(h, s.scissor.has_value()); if (s.scissor) mix(h, *s.scissor);
        mix(h, t.projection); mix(h, t.current); mix(h, t.loaded_normal_rows);
        if (indexed) { mix(h, t.position_rows); mix(h, t.normal_rows); } else for (uint32_t i = 0; i < 3; ++i) { if (row + i < 64) mix(h, t.position_rows[row + i]); mix(h, t.normal_rows[(row & 31) + i]); }
        mix(h, u.materials); mix(h, u.ambient); mix(h, u.lights); mix(h, u.tex_rows); mix(h, u.post_rows); mix(h, u.registers); mix(h, u.konst); mix(h, u.pixel); mix(h, u.fog); mix(h, u.indirect);
        mix(h, d.material); mix(h, u.ind_cmd); mix(h, u.channels); mix(h, u.tex_gens); mix(h, u.tex_posts); for (const auto* x : d.textures) mix(h, x->get()); mix(h, d.wrap);
        const auto& b = d.blend; for (const uint8_t x : {b.mode, b.source, b.destination, b.logic, uint8_t(b.color_write), uint8_t(b.alpha_write)}) mix(h, x);
        const auto& v = d.versions; for (const uintptr_t x : {v.state, v.projection, v.rows, v.normals, v.lights, v.coords, v.registers, v.few, v.program, v.textures}) mix(h, x);
        seen.push_back(h); if (slow && seen.size() % 64 == 0) std::this_thread::sleep_for(std::chrono::microseconds(slow));
    }
    void sealed(const gx::FramePacket& p) override { uint64_t h = 2; mix(h, p.present); mix(h, p.clear_color); mix(h, p.clear_depth); mix(h, p.display_source); seen.push_back(h); }
};
struct Game {   // the reader's state, changed at random with its versions
    std::mt19937 random; gx::State state; gx::Transforms transforms; gx::DrawUniform uniforms; gx::TevMaterial material; gx::BlendState blend; std::array<std::shared_ptr<const gx::TexturePixels>, 8> textures; std::array<uint8_t, 8> wrap{};
    std::shared_ptr<const gx::TextureBank> bank; gx::CurrentDraw::Versions versions; std::vector<std::shared_ptr<const gx::MeshBuffers>> meshes; std::vector<std::shared_ptr<const gx::TexturePixels>> pictures;
    explicit Game(uint32_t seed) : random(seed) { for (int i = 0; i < 40; ++i) { meshes.push_back(std::make_shared<gx::MeshBuffers>()); pictures.push_back(std::make_shared<gx::TexturePixels>()); } }
    bool chance(uint32_t n) { return random() % n == 0; }
    template <class T> void noise(T& value) { static_assert(std::is_trivially_copyable_v<T>); auto* p = reinterpret_cast<uint8_t*>(&value); for (int i = 0; i < 3; ++i) p[random() % sizeof value] = uint8_t(random()); }
    void change() {
        auto& u = uniforms;
        if (chance(6)) { ++versions.state; state.cull = uint8_t(random() & 3); state.descriptors[0] = chance(3) ? gx::Mode::direct : gx::Mode::none; if (chance(2)) state.viewport.reset(); else state.viewport = {float(random() % 640), 0, 640, 480, 0, 1}; if (chance(2)) state.scissor.reset(); else state.scissor = {int(random() % 640), 0, 640, 480}; }
        if (chance(20)) { ++versions.projection; noise(transforms.projection); }
        if (chance(2)) { ++versions.rows; noise(transforms.position_rows); }
        if (chance(3)) { ++versions.rows; transforms.current = random() % 64; }
        if (chance(3)) { ++versions.normals; noise(transforms.normal_rows); transforms.loaded_normal_rows.flip(random() % 64); }
        if (chance(5)) { ++versions.lights; noise(u.materials); noise(u.ambient); noise(u.lights); }
        if (chance(5)) { ++versions.coords; noise(u.tex_rows); noise(u.post_rows); }
        if (chance(4)) { ++versions.registers; noise(u.registers); noise(u.konst); }
        if (chance(6)) { ++versions.few; ++versions.program; noise(u.pixel); noise(u.fog); noise(u.indirect); }
        if (chance(6)) { ++versions.program; noise(material); noise(u.ind_cmd); noise(u.channels); noise(u.tex_gens); noise(u.tex_posts); blend.mode = uint8_t(random() & 3); blend.source = uint8_t(random() & 7); blend.alpha_write = random() & 1; }
        if (chance(4)) { ++versions.textures; const size_t i = random() % 8; textures[i] = chance(5) ? nullptr : pictures[random() % pictures.size()]; wrap[i] = uint8_t(random()); }
    }
    void play(uc::GxDirect& to, int draws) {
        for (int n = 0; n < draws; ++n) {
            change(); const auto& mesh = meshes[random() % meshes.size()]; gx::CurrentDraw d{uint8_t(random()), mesh, state, transforms, uniforms, material, blend, {}, wrap, bank, versions}; for (size_t i = 0; i < 8; ++i) d.textures[i] = &textures[i]; to.draw(d);
            if (chance(90)) { gx::FramePacket p; p.present = chance(3); noise(p.clear_color); p.clear_depth = random() & 0xFFFFFF; noise(p.display_source); to.sealed(p); }
        }
    }
};
}
int main() {
    for (uint32_t seed = 1; seed <= 12; ++seed) {
        Digest plain, relayed; relayed.slow = seed % 3 == 0 ? 200 : 0; Game a(seed), b(seed); b.meshes = a.meshes; b.pictures = a.pictures; const int draws = 20000;
        a.play(plain, draws); { uc::DrawRelay relay(relayed, {}); b.play(relay, draws); if (seed & 1) { relay.drain(); CHECK(relayed.seen == plain.seen); } } CHECK(relayed.seen == plain.seen);   // the end of the relay draws what is left
    }
    {   // what the thread throws reaches the reader, and what is still in the ring is let go
        Digest broken; broken.fail_at = 500; Game game(99); const auto mesh = game.meshes[0]; bool thrown = false;
        { uc::DrawRelay relay(broken, {}); try { for (;;) game.play(relay, 1000); } catch (const std::runtime_error&) { thrown = true; } }
        CHECK(thrown); CHECK(mesh.use_count() == 2);
    }
    { Digest none; uc::DrawRelay relay(none, {}); }   // never used
    std::puts("relayed draws are the same");
}
