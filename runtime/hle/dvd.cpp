#include "dvdfs.h"
#include "fatal.h"
#include "guest_call.h"
#include "hle/os.h"
#include "hle/os_layout.h"
#include <chrono>
#include <algorithm>
#include <cstdlib>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace uc;

namespace {
DvdFs* g_fs;
DvdStats g_stats;
bool g_log = false;
bool g_log_opens = false;   // file opens alone: they tell a support log which stage or movie the game was in
std::mutex g_m;
std::string g_area_script, g_area_room, g_area_movie;   // the latest stage script, room and movie the game opened (under g_m)
// The stage is not stored in any guest word (docs/spikes/M2-game-state.md), but loading it opens Data/script/sNNcN.arc and Data/bg/rNNN.rarc.
std::string stem_after(const std::string& path, std::string_view prefix, std::string_view suffix) {
    if (path.size() <= prefix.size() + suffix.size() || path.compare(0, prefix.size(), prefix) != 0 || path.compare(path.size() - suffix.size(), suffix.size(), suffix) != 0) return {};
    auto name = path.substr(prefix.size(), path.size() - prefix.size() - suffix.size());
    return name.find('/') == std::string::npos ? name : std::string{};
}
std::function<void(const std::string&,uint64_t)> g_movie_opened;
void note_area(const std::string& path) {
    std::lock_guard lock(g_m);
    if (auto script = stem_after(path, "Data/script/s", ".arc"); !script.empty()) g_area_script = "s" + script;
    else if (auto room = stem_after(path, "Data/bg/r", ".rarc"); !room.empty()) g_area_room = "r" + room;
    else if (auto movie = stem_after(path, "Data/movie/", ".sfd"); !movie.empty()) g_area_movie = movie;
}
std::condition_variable g_cv;
std::deque<std::function<void()>> g_jobs;
std::thread g_thread;
bool g_stopping = true;
std::set<uint32_t> g_cancelled;   // command blocks whose in-flight read was cancelled (baton holder only)
std::map<uint32_t, DvdFs::Snapshot> g_open;   // file info address -> the version of the file that was opened there (guarded by g_m)

#ifdef UC_VITA_CODE
// The guest opens a voice, then asks for two headers and several small blocks
// in the same step. Only the guest holding the baton touches these buffers.
// Every read opens the file again, which costs a Vita about 9 ms.
// UC_VITA_STREAM_CACHE: 0 off, 1 on (default), 2 reads every block again and compares.
struct StreamBlock {
    int entry = -1;
    uint32_t handle = 0, start = 0, size = 0;
    uint8_t data[65536];
};
StreamBlock streams[2];
unsigned next_stream = 0;
int stream_mode = 0;
uint32_t stream_fills = 0, stream_hits = 0;

void forget_stream(uint32_t handle) {
    for (auto& b : streams) if (b.handle == handle) b.entry = -1;
}
bool read_stream(uint32_t handle, const DvdFs::Snapshot& file, uint32_t offset,
                 uint32_t len, std::vector<uint8_t>& dst) {
    if (!len || len > sizeof streams[0].data || offset >= file.size ||
        uint64_t(offset) + len >= uint64_t(file.size) + 32) return false;
    const auto n = std::min(len, file.size - offset);
    for (auto& b : streams) {
        if (b.handle != handle || b.entry != file.entry) continue;
        if (offset < b.start || uint64_t(offset) + n > uint64_t(b.start) + b.size) {
            b.size = 0;
            const auto wanted = std::min<uint32_t>(sizeof b.data, file.size - offset);
            if (g_fs->read(file, b.data, wanted, offset) != wanted) return false;
            b.start = offset;
            b.size = wanted;
            ++stream_fills;
        } else ++stream_hits;
        dst.assign(len, 0);
        std::memcpy(dst.data(), b.data + (offset - b.start), n);
        return true;
    }
    return false;
}
#endif

// The version of the file a command block opened, or, for a block this layer never opened (a guest-built file info), what the entry holds now.
std::optional<DvdFs::Snapshot> open_version(uint32_t file_info, int entry) {
    {
        std::lock_guard lock(g_m);
        const auto it = g_open.find(file_info);
        if (it != g_open.end() && it->second.entry == entry) return it->second;
    }
    return g_fs->snapshot(entry);
}

void enqueue(std::function<void()> job) {   // one worker keeps requests in order, like the drive
    std::lock_guard<std::mutex> lk(g_m);
    if (g_stopping) throw ThreadExit{};
    g_jobs.push_back(std::move(job));
    g_cv.notify_one();
}

std::string cstr(ppc::Ctx& c, uint32_t a) {
    std::string s;
    while (s.size() < 1024) { char ch = char(ppc::rd8(c, a++)); if (!ch) break; s.push_back(ch); }
    return s;
}

bool guest_range_ok(uint32_t a, uint32_t len) {   // MEM1 or MEM2 only
    uint64_t end = uint64_t(a) + len;
    return (a >= 0x80000000u && end <= 0x81800000ull) || (a >= 0x90000000u && end <= 0x94000000ull);
}

// Reads len bytes at offset into dst; the tail past the end of the file (at most 31 bytes) is zero.
// The bounds are the SDK's own (DVDReadAsyncPrio): offset <= length and offset + len < length + 32.
int64_t read_padded(const std::optional<DvdFs::Snapshot>& file, std::vector<uint8_t>& dst, uint32_t len, uint32_t offset) {
    if (!file) return -1;   // a bad entry or a directory
    const uint32_t length = file->size;
    if (offset > length || uint64_t(offset) + len >= uint64_t(length) + 32) return -1;
    dst.assign(len, 0);
    int64_t n = g_fs->read(*file, dst.data(), len, offset);
    return n < 0 ? -1 : int64_t(len);
}
}  // namespace

namespace uc {
struct DvdSnapshot {
    std::map<uint32_t,DvdFs::Snapshot> open;
    std::set<uint32_t> cancelled;
    DvdStats stats;
};
std::shared_ptr<const DvdSnapshot> dvd_checkpoint() {
    std::lock_guard lock(g_m);
    return std::make_shared<DvdSnapshot>(DvdSnapshot{g_open,g_cancelled,g_stats});
}
void dvd_restore(const DvdSnapshot& saved) {
    std::lock_guard lock(g_m);
#ifdef UC_VITA_CODE
    for (auto& b : streams) b.entry = -1;
#endif
    g_open=saved.open; g_cancelled=saved.cancelled; g_stats=saved.stats;
}
void dvd_hle_shutdown() {
    {
        std::lock_guard lock(g_m);
        g_stopping = true;
        g_jobs.clear();
    }
    g_cv.notify_all();
    if (g_thread.joinable()) g_thread.join();
#ifdef UC_VITA_CODE
    if (g_fs && stream_mode) std::fprintf(stderr, "[stream-cache] fills=%u hits=%u\n", stream_fills, stream_hits);
    for (auto& b : streams) b.entry = -1;
#endif
    g_fs = nullptr;
}
void dvd_hle_init(DvdFs& fs) {
    dvd_hle_shutdown();
#ifdef UC_VITA_CODE
    const char* text = std::getenv("UC_VITA_STREAM_CACHE");
    stream_mode = text && text[0] >= '0' && text[0] <= '2' && !text[1] ? text[0]-'0' : 1;
    stream_fills = stream_hits = next_stream = 0;
#endif
    g_fs = &fs; g_cancelled.clear();
    { std::lock_guard lock(g_m); g_open.clear(); }
    { std::lock_guard lock(g_m); g_stopping = false; g_stats = {}; }
    g_thread = std::thread([] {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock lock(g_m);
                g_cv.wait(lock, [] { return g_stopping || !g_jobs.empty(); });
                if (g_stopping) return;
                job = std::move(g_jobs.front()); g_jobs.pop_front();
            }
            try { job(); }
            catch (const std::exception& error) { fatal("DVD worker failed: %s", error.what()); }
        }
    });
}
DvdStats dvd_stats() { std::lock_guard lock(g_m); return g_stats; }
std::string dvd_area() {
    std::lock_guard lock(g_m);
    return "script=" + (g_area_script.empty() ? "-" : g_area_script) + " room=" + (g_area_room.empty() ? "-" : g_area_room) + " movie=" + (g_area_movie.empty() ? "-" : g_area_movie);
}
void dvd_on_movie(std::function<void(const std::string&,uint64_t)> opened) { g_movie_opened = std::move(opened); }
void dvd_log(bool on,bool opens) { g_log = on; g_log_opens = opens; }
}  // namespace uc

void hle_DVDInit(ppc::Ctx&) {}
void hle_DVDConvertPathToEntrynum(ppc::Ctx& c) { c.r[3] = uint32_t(g_fs->entry_of(cstr(c, c.r[3]))); }
static void open_entry(ppc::Ctx& c, int e, uint32_t fi) {
    if (e < 0 || e >= int(g_fs->entry_count()) || g_fs->is_dir(e)) { c.r[3] = 0; return; }
    const auto version = g_fs->snapshot(e);                 // the file as it is now: a later overlay swap does not change what this handle reads
    if (!version) { c.r[3] = 0; return; }
    { std::lock_guard lock(g_m); g_open[fi] = *version; }
    ppc::wr32(c, fi + layout::kFiStart, uint32_t(e));       // the disc offset is replaced by the entry number
    ppc::wr32(c, fi + layout::kFiLength, version->size);
    ppc::wr32(c, fi + layout::kFiCallback, 0);
    ppc::wr32(c, fi + layout::kCbState, 0);                 // DVD_STATE_END
    { std::lock_guard lock(g_m); ++g_stats.opens; }
    const auto path = g_fs->path_of(e);
#ifdef UC_VITA_CODE
    forget_stream(fi);
    if (stream_mode && path.starts_with("Data/sound/stream/") && path.ends_with(".brstm")) {
        auto& b = streams[0].entry < 0 ? streams[0] : streams[1].entry < 0 ? streams[1] : streams[next_stream++ % 2];
        b.handle = fi; b.entry = e; b.size = 0;
    }
#endif
    note_area(path);
    if (g_movie_opened) if (const auto movie = stem_after(path, "Data/movie/", ".sfd"); !movie.empty()) g_movie_opened(movie, g_fs->length(e));
    if (g_log || g_log_opens) std::fprintf(stderr, "[dvd] open %s\n", path.c_str());
    c.r[3] = 1;
}
void hle_DVDFastOpen(ppc::Ctx& c) { open_entry(c, int(c.r[3]), c.r[4]); }
void hle_DVDOpen(ppc::Ctx& c) { open_entry(c, g_fs->entry_of(cstr(c, c.r[3])), c.r[4]); }
void hle_DVDClose(ppc::Ctx& c) {
#ifdef UC_VITA_CODE
    forget_stream(c.r[3]);
#endif
    { std::lock_guard lock(g_m); g_open.erase(c.r[3]); }
    c.r[3] = 1;
}

// DVDReadPrio(fileInfo, buf, len, offset, prio) -> bytes read or -1
void hle_DVDReadPrio(ppc::Ctx& c) {
    uint32_t fi = c.r[3], buf = c.r[4], len = c.r[5], off = c.r[6];
    int e = int(ppc::rd32(c, fi + layout::kFiStart));
    if (!guest_range_ok(buf, len)) fatal("DVDReadPrio into an invalid guest buffer %08X+%u", buf, len);
    if (g_log) std::fprintf(stderr, "[dvd] read %s offset %u length %u\n", g_fs->path_of(e).c_str(), off, len);
    std::vector<uint8_t> data;
    const auto version = open_version(fi, e);
#ifdef UC_VITA_CODE
    const bool cached = stream_mode && version && read_stream(fi, *version, off, len, data);
    if (cached && stream_mode == 2) {
        std::vector<uint8_t> check;
        if (read_padded(version, check, len, off) < 0 || check != data)
            fatal("stream cache mismatch entry %d offset %u length %u", e, off, len);
    }
    int64_t n = cached ? int64_t(len) : read_padded(version, data, len, off);
#else
    int64_t n = read_padded(version, data, len, off);
#endif
    if (n < 0) { c.r[3] = uint32_t(-1); return; }
    std::memcpy(ppc::hp(c, buf), data.data(), len);
    gx::note_device_write(buf,len);
    { std::lock_guard lock(g_m); ++g_stats.reads; g_stats.bytes += len; }
    c.r[3] = len;
}

// DVDReadAsyncPrio(fileInfo, buf, len, offset, callback, prio) -> 1; callback(result, fileInfo) runs in interrupt context
void hle_DVDReadAsyncPrio(ppc::Ctx& c) {
    uint32_t fi = c.r[3], buf = c.r[4], len = c.r[5], off = c.r[6], cb = c.r[7];
    int e = int(ppc::rd32(c, fi + layout::kFiStart));
    if (!guest_range_ok(buf, len)) fatal("DVDReadAsyncPrio into an invalid guest buffer %08X+%u", buf, len);
    if (g_log) std::fprintf(stderr, "[dvd] read %s offset %u length %u\n", g_fs->path_of(e).c_str(), off, len);
    ppc::wr32(c, fi + layout::kCbState, 1);                 // DVD_STATE_BUSY
    const auto version = open_version(fi, e);
    Sched& s = os_sched();
    const GuestBase mem = c.mem;
    const uint64_t generation=s.async_begin();
    enqueue([=, &s] {
        auto data = std::make_shared<std::vector<uint8_t>>();
        int64_t n = read_padded(version, *data, len, off);
        s.post_external([=, &s] {                           // runs on the baton holder, with interrupts enabled
            ppc::Ctx& ic = s.irq_ctx();
            if (g_cancelled.erase(fi)) return;               // DVDCancel already answered for this command block
            if (n >= 0) { std::memcpy(mem + (buf & 0x3FFFFFFFu), data->data(), len); gx::note_device_write(buf, len); std::lock_guard lock(g_m); ++g_stats.reads; g_stats.bytes += len; }
            ppc::wr32(ic, fi + layout::kCbState, n < 0 ? uint32_t(-1) : 0u);   // DVD_STATE_END or FATAL_ERROR
            if (cb) call_guest(ic, cb, {uint32_t(n < 0 ? -1 : int64_t(len)), fi});
        },Sched::EventKind::Dvd,generation);
    });
    c.r[3] = 1;
}

// DVDCancel(block) -> 0 / DVDCancelAsync(block, callback) -> 1. A read in flight (state 1) is dropped and the block becomes
// DVD_STATE_CANCELED (10); the cancel callback runs in interrupt context.
static void cancel_block(ppc::Ctx& c, uint32_t block) {
    if (ppc::rd32(c, block + layout::kCbState) == 1) { g_cancelled.insert(block); ppc::wr32(c, block + layout::kCbState, 10); }
}
void hle_DVDCancel(ppc::Ctx& c) { cancel_block(c, c.r[3]); c.r[3] = 0; }
void hle_DVDCancelAsync(ppc::Ctx& c) {
    uint32_t block = c.r[3], cb = c.r[4];
    cancel_block(c, block);
    Sched& s = os_sched();
    if (cb) s.post_external([=, &s] { call_guest(s.irq_ctx(), cb, {0u, block}); },Sched::EventKind::Dvd);
    c.r[3] = 1;
}
