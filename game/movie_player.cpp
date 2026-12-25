#include "movie_player.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <dav1d/dav1d.h>
#include <deque>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace uc {
namespace {
constexpr size_t kAhead = 6;                                   // decoded pictures kept: 5 MB each
constexpr auto kPatience = std::chrono::milliseconds(40);      // the longest a frame of the game waits for its picture
constexpr uint32_t kMaxSide = 4096, kMaxPacket = 16u << 20;

struct Picture { uint32_t number; std::shared_ptr<const gx::TexturePixels> pixels; };

// The game's own conversion: its tables, then BT.601 over the full range.
using Tone = std::array<uint8_t, 768>;
std::shared_ptr<const gx::TexturePixels> to_rgba(const Dav1dPicture& from, const Tone& tone) {
    if (from.p.layout != DAV1D_PIXEL_LAYOUT_I420 || from.p.bpc != 8) throw std::runtime_error("not an 8-bit 4:2:0 picture");
    const uint32_t width = uint32_t(from.p.w), height = uint32_t(from.p.h);
    auto to = std::make_shared<gx::TexturePixels>();
    to->guest_width = to->desc_width = 640; to->guest_height = to->desc_height = 480;
    to->levels.push_back({width, height, std::vector<uint8_t>(size_t(width) * height * 4)});
    const auto clamp = [](int v) { return uint8_t(v < 0 ? 0 : v > 255 * 256 ? 255 : v >> 8); };
    for (uint32_t y = 0; y < height; ++y) {
        const auto* luma = static_cast<const uint8_t*>(from.data[0]) + ptrdiff_t(y) * from.stride[0];
        const auto* cb = static_cast<const uint8_t*>(from.data[1]) + ptrdiff_t(y / 2) * from.stride[1];
        const auto* cr = static_cast<const uint8_t*>(from.data[2]) + ptrdiff_t(y / 2) * from.stride[1];
        uint8_t* out = &to->levels[0].rgba[size_t(y) * width * 4];
        for (uint32_t x = 0; x < width; ++x, out += 4) {
            const int l = 256 * tone[luma[x]] + 128, b = tone[256 + cb[x / 2]] - 128, r = tone[512 + cr[x / 2]] - 128;
            out[0] = clamp(l + 359 * r); out[1] = clamp(l - 88 * b - 183 * r); out[2] = clamp(l + 454 * b); out[3] = 255;
        }
    }
    return to;
}

// One file from its first picture on.
class Decoder {
public:
    explicit Decoder(const std::filesystem::path& path) : file_(path, std::ios::binary) {
        uint8_t head[32];
        if (!file_.read(reinterpret_cast<char*>(head), sizeof head) || std::memcmp(head, "DKIF", 4) || std::memcmp(head + 8, "AV01", 4)) throw std::runtime_error("not an AV1 movie");
        Dav1dSettings settings;
        dav1d_default_settings(&settings);
        settings.n_threads = 2; settings.max_frame_delay = 1; settings.frame_size_limit = kMaxSide * kMaxSide;
        if (dav1d_open(&context_, &settings) < 0) throw std::runtime_error("the AV1 decoder did not start");
    }
    Decoder(const Decoder&) = delete;
    ~Decoder() { dav1d_data_unref(&data_); dav1d_close(&context_); }
    // The next picture, or null at the end of the file.
    std::shared_ptr<const gx::TexturePixels> next(const Tone& tone) {
        for (;;) {
            if (!data_.sz && !ended_) read();
            if (data_.sz) if (const int result = dav1d_send_data(context_, &data_); result < 0 && result != DAV1D_ERR(EAGAIN)) throw std::runtime_error("damaged data");
            Dav1dPicture picture{};
            const int result = dav1d_get_picture(context_, &picture);
            if (!result) {
                const std::unique_ptr<Dav1dPicture, void (*)(Dav1dPicture*)> keep(&picture, dav1d_picture_unref);
                return to_rgba(picture, tone);
            }
            if (result != DAV1D_ERR(EAGAIN)) throw std::runtime_error("damaged picture");
            if (ended_ && !data_.sz) return {};
        }
    }
private:
    void read() {
        uint8_t head[12];
        if (!file_.read(reinterpret_cast<char*>(head), sizeof head)) { ended_ = true; return; }
        const uint32_t size = uint32_t(head[0]) | uint32_t(head[1]) << 8 | uint32_t(head[2]) << 16 | uint32_t(head[3]) << 24;
        uint8_t* to = size && size <= kMaxPacket ? dav1d_data_create(&data_, size) : nullptr;
        if (!to || !file_.read(reinterpret_cast<char*>(to), size)) throw std::runtime_error("truncated");
    }
    std::ifstream file_;
    Dav1dContext* context_ = nullptr;
    Dav1dData data_{};
    bool ended_ = false;
};
} // namespace

struct MoviePlayer::Impl {
    std::filesystem::path folder, path;   // path: the movie to show, empty for none
    std::mutex m; std::condition_variable changed;
    Tone tone{};                          // the pictures at hand were made with it; the game sets it before its first picture
    std::deque<Picture> pictures;         // consecutive numbers
    uint32_t wanted = 0, next = 0;        // the number the game shows; the number the decoder gives next
    uint64_t generation = 0;              // counts openings and rewinds: the thread starts again from picture 0
    bool finished = true, stop = false;   // finished: nothing more comes from this file
    uint32_t shown = 0, asked = 0;        // pictures of this movie, for the log
    std::thread thread;

    void report() { if (asked) std::fprintf(stderr, "[movie] %s: %u of %u pictures shown\n", path.filename().string().c_str(), shown, asked); shown = asked = 0; }
    void restart() { ++generation; pictures.clear(); next = 0; finished = path.empty(); changed.notify_all(); }   // with m held
    void run() {
        std::unique_ptr<Decoder> decoder; uint64_t own = 0;
        std::unique_lock lock(m);
        for (;;) {
            changed.wait(lock, [&] { return stop || own != generation || (!finished && (pictures.size() < kAhead || pictures.front().number < wanted)); });
            if (stop) return;
            const bool fresh = own != generation;
            own = generation;
            if (fresh && finished) { lock.unlock(); decoder.reset(); lock.lock(); continue; }
            const auto file = path; const auto colours = tone;
            lock.unlock();
            std::shared_ptr<const gx::TexturePixels> pixels;
            try {
                if (fresh) { decoder.reset(); decoder = std::make_unique<Decoder>(file); }
                pixels = decoder->next(colours);
            } catch (const std::exception& error) { std::fprintf(stderr, "[movie] %s: %s; the game's own pictures stay\n", file.filename().string().c_str(), error.what()); }
            if (!pixels) decoder.reset();
            lock.lock();
            if (own != generation) continue;
            if (!pixels) finished = true;
            else {
                while (!pictures.empty() && pictures.front().number < wanted) pictures.pop_front();
                pictures.push_back({next++, std::move(pixels)});
            }
            changed.notify_all();
        }
    }
};

MoviePlayer::MoviePlayer(std::filesystem::path folder) : impl_(std::make_unique<Impl>()) { impl_->folder = std::move(folder); impl_->thread = std::thread([this] { impl_->run(); }); }
MoviePlayer::~MoviePlayer() {
    { std::lock_guard lock(impl_->m); impl_->stop = true; }
    impl_->changed.notify_all();
    impl_->thread.join();
    impl_->report();
}
void MoviePlayer::open(const std::string& movie, uint64_t size) {
    auto path = impl_->folder / (movie + "-" + std::to_string(size) + ".ivf");
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) path.clear();
    std::lock_guard lock(impl_->m);
    if (path == impl_->path && !impl_->wanted) return;   // the game opens a movie twice before it plays it
    impl_->report();
    impl_->path = std::move(path); impl_->wanted = 0; impl_->restart();
}
std::shared_ptr<const gx::TexturePixels> MoviePlayer::picture(uint32_t number, std::span<const uint8_t, 768> tone) {
    auto& i = *impl_;
    std::unique_lock lock(i.m);
    if (i.path.empty()) return {};
    if (!std::ranges::equal(tone, i.tone)) { std::ranges::copy(tone, i.tone.begin()); i.restart(); }
    if (number < i.wanted) { i.wanted = number; if (i.pictures.empty() || number < i.pictures.front().number) i.restart(); }   // the movie began again
    const bool another = number != i.wanted || !i.asked;
    if (number != i.wanted) { i.wanted = number; i.changed.notify_all(); }
    const auto here = [&] { return !i.pictures.empty() && i.pictures.back().number >= number; };
    if (!here() && !i.finished) i.changed.wait_for(lock, kPatience, [&] { return here() || i.finished; });
    i.asked += another;
    for (const auto& picture : i.pictures) if (picture.number == number) {
        if (!i.shown) std::fprintf(stderr, "[movie] %s: sharper pictures from number %u\n", i.path.filename().string().c_str(), number);
        i.shown += another;
        return picture.pixels;
    }
    return {};
}
} // namespace uc
