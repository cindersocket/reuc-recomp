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
#include <vector>

namespace {
constexpr size_t kHalf = 2u << 20;
// The reader gets the bytes in pieces of this size (UC_GX_STREAM_CHUNK=<bytes>, for timing). A call of a display list is nine bytes, so a piece can stand for many draws.
const size_t kQuantum = [] { const char* text = std::getenv("UC_GX_STREAM_CHUNK"); return std::clamp<size_t>(text ? std::strtoul(text, nullptr, 10) : 16u << 10, 256, 64u << 10); }();
std::vector<uint8_t> g_stream;
size_t g_half = 0;
uint8_t* g_taken = nullptr;         // the first byte not taken yet
void (*g_publish)() = nullptr;
struct List { uint32_t address = 0, capacity = 0, sdk = 0; uint8_t* begin = nullptr; bool restore = false, overflow = false; uint8_t shadow[0x600]; };
std::unique_ptr<List> g_list;       // the display list being recorded
uc::GxStreamOut g_main;             // the command buffer's position meanwhile
uint8_t* half_end() { return g_stream.data() + (g_half + 1) * kHalf; }
}
namespace uc {
void gx_stream_reset(void (*publish)()) {
    if (g_stream.empty()) g_stream.resize(2 * kHalf);
    g_list.reset(); g_publish = publish; g_half = 0; g_taken = g_stream.data(); gx_stream_out = {g_taken, g_taken + kQuantum};
}
std::span<const std::byte> gx_stream_take() {
    if (g_stream.empty()) return {};
    const auto& out = g_list ? g_main : gx_stream_out;
    const std::span<const std::byte> bytes{reinterpret_cast<const std::byte*>(g_taken), size_t(out.at - g_taken)};
    g_taken = out.at;
    return bytes;
}
bool gx_stream_wants_switch() { return half_end() - (g_list ? g_main : gx_stream_out).at < ptrdiff_t(kHalf / 2); }
void gx_stream_switch() { g_half ^= 1; g_taken = g_stream.data() + g_half * kHalf; (g_list ? g_main : gx_stream_out) = {g_taken, g_taken + kQuantum}; }
void gx_stream_full(int size, uint32_t value) {
    auto& out = gx_stream_out;
    if (g_list) {   // GXEndDisplayList reports the failed list with length zero; its last three bytes take this way too
        if (out.end - out.at < size) { g_list->overflow = true; return; }
        for (int i = size - 1; i >= 0; --i) *out.at++ = uint8_t(value >> (i * 8));
        return;
    }
    if (g_stream.empty()) gx_stream_reset(nullptr);
    else {
        if (g_publish) g_publish();
        out.end = std::min(out.at + kQuantum, half_end());
        if (out.end - out.at < 4) throw gx::Error(gx::ErrorCode::truncated, 0xCC008000, kHalf, kHalf + size_t(size));
    }
    gx_stream_write(size, value);
}
}
// GXBeginDisplayList and GXEndDisplayList point the processor's write gatherer at the list. Here the bytes go straight to the list's memory.
void hle_GXStreamBeginList(ppc::Ctx& c) {
    const uint32_t address = c.r[3], capacity = c.r[4], sdk = ppc::rd32(c, c.r[2] - 8968);
    if (g_list) throw gx::Error(gx::ErrorCode::sequence, 0x80288528, 0, 1);
    if ((address & 31) || capacity < 32 || (capacity & 31)) throw gx::Error(gx::ErrorCode::layout, address, 32, capacity);
    if (ppc::rd32(c, sdk + 0x5FC)) uc::call_guest(c, 0x80284D58, {});   // the state set so far belongs before the list
    auto list = std::make_unique<List>();
    list->address = address; list->capacity = capacity; list->sdk = sdk; list->begin = ppc::hp(c, address);
    list->restore = ppc::rd8(c, sdk + 0x5F9) != 0;
    if (list->restore) std::memcpy(list->shadow, ppc::hp(c, sdk), sizeof list->shadow);
    ppc::wr8(c, sdk + 0x5F8, 1);
    g_main = uc::gx_stream_out; g_list = std::move(list);
    uc::gx_stream_out = {g_list->begin, g_list->begin + capacity};
}
// DCFlushRange, DCStoreRange and their NoSync twins: from here on the chip sees what the processor wrote.
void hle_GXStreamFlushRange(ppc::Ctx& c) { if (const uint32_t start = c.r[3] & ~31u; c.r[4]) gx::note_device_write(start, c.r[3] - start + c.r[4]); }
void hle_GXStreamEndList(ppc::Ctx& c) {
    if (!g_list) throw gx::Error(gx::ErrorCode::sequence, 0x802885D8, 1, 0);
    uc::call_guest(c, 0x80284504, {});   // GXFlush: dirty state followed by 32 NOP bytes
    const auto list = std::move(g_list);
    const uint32_t length = list->overflow ? 0 : uint32_t(uc::gx_stream_out.at - list->begin) & ~31u;
    uc::gx_stream_out = g_main;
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
