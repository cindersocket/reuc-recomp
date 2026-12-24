#pragma once
// Draws on another thread than the one that reads the command stream. The reader's state is only valid during its call, so each draw writes the parts of it that have another
// version than in the draw before into a ring, and the thread keeps its own copy of the state up to date with them. The parts are those of CommandProcessor::verify_versions.
// Of the matrices a draw that uses one of them sends that one; the renderer reads no other.
// At the end of a picture the reader waits until the one before is drawn, so that no picture is ever queued behind another.
#include "doorbell.h"
#include "gx_direct.h"
#include <atomic>
#include <bit>
#include <chrono>
#include <cstring>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <thread>

namespace uc {
class DrawRelay final : public GxDirect {
public:
    // `to` gets the calls on the new thread, which runs `begin` first (its core, its priority).
    DrawRelay(GxDirect& to, std::function<void()> begin) : to_(to), ring_(new (std::align_val_t{16}) std::byte[kSize]), thread_([this, begin = std::move(begin)] { if (begin) begin(); work(); }) {}
    ~DrawRelay() override {
        stop_.store(true); wake(); space_.ring(); thread_.join();
        while (read_.load() != written_.load()) take(false);
        ::operator delete[](ring_, std::align_val_t{16});
    }
    DrawRelay(const DrawRelay&) = delete;
    DrawRelay& operator=(const DrawRelay&) = delete;

    void draw(const gx::CurrentDraw& d) override {
        const auto& v = d.versions; const auto& t = d.transforms; const auto& u = d.uniforms;
        const bool indexed = d.state.descriptors[0] != gx::Mode::none; const uint32_t row = t.current & 63, normal = row & 31;
        Writer w(room()); Head& h = *w.add<Head>(); h = Head{}; h.kind = Head::draw; h.primitive = d.primitive; h.blend = d.blend; h.current = t.current; h.versions = v;
        new (w.add<Mesh>()) Mesh(d.mesh);
        const auto part = [&](uint32_t bit, uintptr_t& sent, uintptr_t now) { if (sent == now) return false; sent = now; h.parts |= bit; return true; };
        if (part(kState, sent_.state, v.state)) { auto& s = *new (w.add<Fixed>()) Fixed; s = {d.state.cull, d.state.descriptors, d.state.viewport, d.state.scissor}; }
        if (part(kProjection, sent_.projection, v.projection)) w.put(t.projection);
        if (sent_.rows != v.rows || (indexed ? !all_rows_ : !all_rows_ && row_ != row)) {
            sent_.rows = v.rows; all_rows_ = indexed; row_ = row; h.parts |= indexed ? kAllRows : kRows;
            if (indexed) w.put(t.position_rows); else w.copy(&t.position_rows[row], rows(row) * sizeof t.position_rows[0]);
        }
        if (sent_.normals != v.normals || (indexed ? !all_normals_ : !all_normals_ && normal_ != normal)) {
            sent_.normals = v.normals; all_normals_ = indexed; normal_ = normal; h.parts |= indexed ? kAllNormals : kNormals; w.put(t.loaded_normal_rows);
            if (indexed) w.put(t.normal_rows); else w.copy(&t.normal_rows[normal], 3 * sizeof t.normal_rows[0]);
        }
        if (part(kLights, sent_.lights, v.lights)) { w.put(u.materials); w.put(u.ambient); w.put(u.lights); }
        if (part(kCoords, sent_.coords, v.coords)) { w.put(u.tex_rows); w.put(u.post_rows); }
        if (part(kRegisters, sent_.registers, v.registers)) { w.put(u.registers); w.put(u.konst); }
        if (part(kFew, sent_.few, v.few)) few(w, u);
        if (part(kProgram, sent_.program, v.program)) { few(w, u); w.put(d.material); w.put(u.ind_cmd); w.put(u.channels); w.put(u.tex_gens); w.put(u.tex_posts); }
        if (part(kTextures, sent_.textures, v.textures)) { for (const auto* x : d.textures) new (w.add<Texture>()) Texture(*x); w.put(d.wrap); }
        publish(w, h, false);
    }
    void sealed(const gx::FramePacket& packet) override {
        Writer w(room()); Head& h = *w.add<Head>(); h = Head{}; h.kind = Head::seal; new (w.add<Packet>()) Packet(std::make_unique<gx::FramePacket>(packet)); publish(w, h, true);
        if (!packet.present) return;
        ++pictures_; until([&] { return shown_.load() + 1 >= pictures_; });
    }
    // Milliseconds since the last call, if `timed` was set before the first draw: the reader waiting for the thread, the thread waiting for draws.
    std::pair<double, double> waited() { return {held_.exchange(0) / 1e6, idle_.exchange(0) / 1e6}; }
    bool timed = false;
    void drain() { until([&] { return read_.load() == written_.load(); }); }   // everything given so far is drawn

private:
    static constexpr size_t kSize = 1 << 20, kLargest = 8192;   // of the ring, of a record
    static constexpr uint32_t kState = 1, kProjection = 2, kRows = 4, kAllRows = 8, kNormals = 16, kAllNormals = 32, kLights = 64, kCoords = 128, kRegisters = 256, kFew = 512, kProgram = 1024, kTextures = 2048;
    using Mesh = std::shared_ptr<const gx::MeshBuffers>; using Texture = std::shared_ptr<const gx::TexturePixels>; using Packet = std::unique_ptr<gx::FramePacket>;
    struct Head { enum Kind : uint8_t { draw, seal, skip } kind = skip; uint8_t primitive = 0; gx::BlendState blend; uint32_t size = 0, parts = 0, current = 0; gx::CurrentDraw::Versions versions; };
    struct Fixed { uint8_t cull = 0; decltype(gx::State::descriptors) descriptors{}; decltype(gx::State::viewport) viewport; decltype(gx::State::scissor) scissor; };
    static_assert(std::is_trivially_copyable_v<Head> && std::is_trivially_destructible_v<Fixed>);
    struct Cursor {
        explicit Cursor(std::byte* at) : begin(at), at(at) {}
        std::byte *begin, *at;
        std::byte* bytes(size_t size) { std::byte* p = at; at += (size + 7) & ~size_t(7); return p; }
        template <class T> T* add() { static_assert(alignof(T) <= 8); return reinterpret_cast<T*>(bytes(sizeof(T))); }
    };
    struct Writer : Cursor {
        using Cursor::Cursor;
        void copy(const void* from, size_t size) { std::memcpy(bytes(size), from, size); }
        template <class T> void put(const T& value) { static_assert(std::is_trivially_copyable_v<T>); copy(&value, sizeof value); }
    };
    struct Reader : Cursor {
        using Cursor::Cursor;
        void copy(void* to, size_t size) { std::memcpy(to, bytes(size), size); }
        template <class T> void get(T& value) { static_assert(std::is_trivially_copyable_v<T>); copy(&value, sizeof value); }
        template <class T> T take() { T* p = add<T>(); T value = std::move(*p); p->~T(); return value; }
    };
    static uint32_t rows(uint32_t row) { return row > 61 ? 64 - row : 3; }
    static void few(Writer& w, const gx::DrawUniform& u) { w.put(u.pixel); w.put(u.fog); w.put(u.indirect); }

    // The reader's side. written_ and read_ count bytes and never wrap in a run (64 bits).
    struct Wait {
        std::atomic<uint64_t>* to; std::chrono::steady_clock::time_point start;
        Wait(std::atomic<uint64_t>& sum, bool on) : to(on ? &sum : nullptr), start(on ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{}) {}
        ~Wait() { if (to) to->fetch_add(uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count())); }
    };
    template <class Done> void until(Done done) {
        if (done()) return;
        const Wait wait(held_, timed);
        while (!done()) {
            waiting_.store(true); if (!done()) { wake(); space_.wait(); } waiting_.store(false);
            if (failed_.load()) std::rethrow_exception(error_);
        }
    }
    std::byte* room() {
        if (failed_.load(std::memory_order_acquire)) std::rethrow_exception(error_);
        uint64_t at = written_.load(std::memory_order_relaxed); const size_t left = kSize - size_t(at % kSize);
        if (left < kLargest) { const auto free = [&] { return at + left - read_.load() <= kSize; }; if (!free()) until(free); Head& h = *new (ring_ + at % kSize) Head; h.size = uint32_t(left); at += left; written_.store(at); }
        const auto free = [&] { return at + kLargest - read_.load() <= kSize; }; if (!free()) until(free);
        return ring_ + at % kSize;
    }
    void publish(Writer& w, Head& h, bool now) {
        h.size = uint32_t((w.at - w.begin + 15) & ~15); const uint64_t at = written_.load(std::memory_order_relaxed) + h.size; written_.store(at);
        if (now || ++quiet_ >= 16) { quiet_ = 0; wake(); }   // a wake-up is a call of the system: not for every draw
    }
    void wake() { if (asleep_.exchange(false)) bell_.ring(); }

    // The thread's side
    void work() {
        for (;;) {
            if (read_.load(std::memory_order_relaxed) == written_.load()) {
                if (stop_.load()) return;
                asleep_.store(true); if (read_.load(std::memory_order_relaxed) != written_.load() || stop_.load()) { if (asleep_.exchange(false)) continue; }   // else a ring is on its way
                { const Wait wait(idle_, timed); bell_.wait(); } continue;
            }
            take(!failed_.load(std::memory_order_relaxed));
        }
    }
    void take(bool use) {
        const uint64_t at = read_.load(std::memory_order_relaxed); Reader r(ring_ + at % kSize); const Head& h = *r.add<Head>(); const uint32_t size = h.size; bool present = false;
        try {
            if (h.kind == Head::draw) { const Mesh mesh = r.take<Mesh>(); update(h, r); if (use) { gx::CurrentDraw d{h.primitive, mesh, state_, transforms_, uniforms_, material_, blend_, {}, wrap_, bank_, h.versions}; for (size_t i = 0; i < 8; ++i) d.textures[i] = &textures_[i]; to_.draw(d); } }
            else if (h.kind == Head::seal) { const Packet packet = r.take<Packet>(); present = packet->present; if (use) to_.sealed(*packet); }
        } catch (...) { error_ = std::current_exception(); failed_.store(true); }
        if (present) shown_.fetch_add(1);
        read_.store(at + size); if (waiting_.load()) { if (waiting_.exchange(false)) space_.ring(); }
    }
    void update(const Head& h, Reader& r) {
        auto& t = transforms_; auto& u = uniforms_; const uint32_t p = h.parts, row = h.current & 63; t.current = h.current; blend_ = h.blend;
        const auto few = [&] { r.get(u.pixel); r.get(u.fog); r.get(u.indirect); };
        if (p & kState) { const Fixed& s = *r.add<Fixed>(); state_.cull = s.cull; state_.descriptors = s.descriptors; state_.viewport = s.viewport; state_.scissor = s.scissor; }
        if (p & kProjection) r.get(t.projection);
        if (p & kAllRows) r.get(t.position_rows); else if (p & kRows) r.copy(&t.position_rows[row], rows(row) * sizeof t.position_rows[0]);
        if (p & (kAllNormals | kNormals)) { r.get(t.loaded_normal_rows); if (p & kAllNormals) r.get(t.normal_rows); else r.copy(&t.normal_rows[row & 31], 3 * sizeof t.normal_rows[0]); }
        if (p & kLights) { r.get(u.materials); r.get(u.ambient); r.get(u.lights); }
        if (p & kCoords) { r.get(u.tex_rows); r.get(u.post_rows); }
        if (p & kRegisters) { r.get(u.registers); r.get(u.konst); }
        if (p & kFew) few();
        if (p & kProgram) { few(); r.get(material_); r.get(u.ind_cmd); r.get(u.channels); r.get(u.tex_gens); r.get(u.tex_posts); }
        if (p & kTextures) { for (auto& x : textures_) x = r.take<Texture>(); r.get(wrap_); }
    }

    GxDirect& to_; std::byte* const ring_;
    gx::CurrentDraw::Versions sent_{0, 0, 0, 0, 0, 0, 0, 0, 0, 0}; bool all_rows_ = false, all_normals_ = false; uint32_t row_ = 0, normal_ = 0, quiet_ = 0; uint64_t pictures_ = 0;   // the reader's
    gx::State state_; gx::Transforms transforms_; gx::DrawUniform uniforms_; gx::TevMaterial material_; gx::BlendState blend_; std::array<Texture, 8> textures_; std::array<uint8_t, 8> wrap_{}; const std::shared_ptr<const gx::TextureBank> bank_;   // the thread's; no bank: the draws that need one are not drawn
    alignas(64) std::atomic<uint64_t> written_{0}; alignas(64) std::atomic<uint64_t> read_{0}; std::atomic<uint64_t> shown_{0}, held_{0}, idle_{0};
    std::atomic<bool> asleep_{false}, waiting_{false}, stop_{false}, failed_{false}; std::exception_ptr error_; Doorbell bell_, space_;
    std::thread thread_;   // last: it uses the others
};
}
