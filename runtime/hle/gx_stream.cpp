// The game's own graphics library runs translated and writes the hardware's command stream (runtime/gx_stream.h). project/gx-stream.cfg, UC_GX_STREAM.
#ifdef UC_GX_STREAM
#include "gx_stream.h"
#include "gx.h"
#include "gx_vertices.h"
#include "guest_call.h"
#include "hle/os.h"
#include <algorithm>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

struct uc::GxStreamList {   // a display list being recorded
    uint32_t address = 0, capacity = 0, sdk = 0; uint8_t* begin = nullptr; bool restore = false, overflow = false; uint8_t shadow[0x600];
    GxStreamOut before;   // where the stream was: it goes on there
};
namespace {
constexpr size_t kHalf = 2u << 20;
// The reader gets the bytes in pieces of this size (UC_GX_STREAM_CHUNK=<bytes>, for timing). A call of a display list is nine bytes, so a piece can stand for many draws.
const size_t kQuantum = [] { const char* text = std::getenv("UC_GX_STREAM_CHUNK"); return std::clamp<size_t>(text ? std::strtoul(text, nullptr, 10) : 16u << 10, 256, 64u << 10); }();
std::vector<uint8_t> g_stream;
size_t g_half = 0;
uint8_t* g_taken = nullptr;         // the first byte not taken yet
void (*g_publish)() = nullptr;
uc::GxStreamOut* g_lent = nullptr;   // who has the command buffer now (gx_stream_lend); null: gx_stream_out
uc::GxStreamOut& buffer() { auto& out = g_lent ? *g_lent : uc::gx_stream_out; return out.list ? out.list->before : out; }   // the command buffer's position, also while a list is recorded
uint8_t* half_end() { return g_stream.data() + (g_half + 1) * kHalf; }
}
namespace uc {
void gx_stream_reset(void (*publish)()) {
    if (g_stream.empty()) g_stream.resize(2 * kHalf);
    delete gx_stream_out.list; g_publish = publish; g_half = 0; g_taken = g_stream.data(); gx_stream_out = {g_taken, g_taken + kQuantum};
}
std::span<const std::byte> gx_stream_take() {
    if (g_stream.empty()) return {};
    const auto& out = buffer();
    const std::span<const std::byte> bytes{reinterpret_cast<const std::byte*>(g_taken), size_t(out.at - g_taken)};
    g_taken = out.at;
    return bytes;
}
bool gx_stream_wants_switch() { return !g_lent && half_end() - buffer().at < ptrdiff_t(kHalf / 2); }
void gx_stream_switch() { g_half ^= 1; g_taken = g_stream.data() + g_half * kHalf; buffer() = {g_taken, g_taken + kQuantum}; }
void gx_stream_lend(GxStreamOut& out, uint8_t* side, size_t size) {
    if (g_lent || gx_stream_out.list) throw std::logic_error("the graphics stream cannot be lent now");
    if (g_stream.empty()) gx_stream_reset(nullptr);
    out = std::exchange(gx_stream_out, {side, side + size}); g_lent = &out;
}
void gx_stream_publish() { if (g_publish && buffer().at != g_taken) g_publish(); }
uint8_t* gx_stream_return() {
    if (!g_lent || g_lent->list) throw std::logic_error("the graphics stream cannot be returned now");
    return std::exchange(gx_stream_out, *std::exchange(g_lent, nullptr)).at;
}
void gx_stream_full(GxStreamOut& out, int size, uint32_t value) {
    if (out.list) {   // GXEndDisplayList reports the failed list with length zero; its last three bytes take this way too
        if (out.end - out.at < size) { out.list->overflow = true; return; }
        for (int i = size - 1; i >= 0; --i) *out.at++ = uint8_t(value >> (i * 8));
        return;
    }
    if (&out != (g_lent ? g_lent : &gx_stream_out)) throw std::logic_error("a graphics stream beside the command buffer is full");
    if (g_stream.empty()) gx_stream_reset(nullptr);
    else {
        if (g_publish) g_publish();
        out.end = std::min(out.at + kQuantum, half_end());
        if (out.end - out.at < 4) throw gx::Error(gx::ErrorCode::truncated, 0xCC008000, kHalf, kHalf + size_t(size));
    }
    gx_stream_write(out, size, value);
}
}
// GXBeginDisplayList and GXEndDisplayList point the processor's write gatherer at the list. Here the bytes go straight to the list's memory.
void hle_GXStreamBeginList(ppc::Ctx& c) {
    const uint32_t address = c.r[3], capacity = c.r[4], sdk = ppc::rd32(c, c.r[2] - 8968);
    if (c.gx->list) throw gx::Error(gx::ErrorCode::sequence, 0x80288528, 0, 1);
    if ((address & 31) || capacity < 32 || (capacity & 31)) throw gx::Error(gx::ErrorCode::layout, address, 32, capacity);
    if (ppc::rd32(c, sdk + 0x5FC)) uc::call_guest(c, 0x80284D58, {});   // the state set so far belongs before the list
    auto list = std::make_unique<uc::GxStreamList>();
    list->address = address; list->capacity = capacity; list->sdk = sdk; list->begin = ppc::hp(c, address);
    list->restore = ppc::rd8(c, sdk + 0x5F9) != 0;
    if (list->restore) std::memcpy(list->shadow, ppc::hp(c, sdk), sizeof list->shadow);
    ppc::wr8(c, sdk + 0x5F8, 1);
    list->before = *c.gx;
    *c.gx = {list->begin, list->begin + capacity, list.get()}; list.release();
}
// DCFlushRange, DCStoreRange and their NoSync twins: from here on the chip sees what the processor wrote.
void hle_GXStreamFlushRange(ppc::Ctx& c) { if (const uint32_t start = c.r[3] & ~31u; c.r[4]) gx::note_device_write(start, c.r[3] - start + c.r[4]); }
void hle_GXStreamEndList(ppc::Ctx& c) {
    if (!c.gx->list) throw gx::Error(gx::ErrorCode::sequence, 0x802885D8, 1, 0);
    uc::call_guest(c, 0x80284504, {});   // GXFlush: dirty state followed by 32 NOP bytes
    const std::unique_ptr<uc::GxStreamList> list(c.gx->list);
    const uint32_t length = list->overflow ? 0 : uint32_t(c.gx->at - list->begin) & ~31u;
    *c.gx = list->before;
    if (length) gx::note_device_write(list->address, length);
    if (list->restore) {
        const uint32_t kept = ppc::rd32(c, list->sdk + 8);
        std::memcpy(ppc::hp(c, list->sdk), list->shadow, sizeof list->shadow); gx::note_write_range(list->sdk, sizeof list->shadow);
        ppc::wr32(c, list->sdk + 8, kept);
    }
    ppc::wr8(c, list->sdk + 0x5F8, 0);
    c.r[3] = length;
}
#endif
