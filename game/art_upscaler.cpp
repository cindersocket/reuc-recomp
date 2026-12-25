#include "art_upscaler.h"
#include "arc/u8.h"
#include "bc7.h"
#include "font_signs.h"
#include "texture_replacement.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <stdexcept>
#include <thread>

namespace uc::art { extern const unsigned char lettering_model[]; extern const size_t lettering_model_size; }   // cmake/embed_file.cmake

namespace uc {
namespace {
constexpr int kScale = 4, kTile = 96;

// Calls work(0..count-1) on several threads; progress(finished) comes on this one.
void parallel(size_t count, unsigned threads, const std::function<void(size_t)>& work, const std::function<void(size_t)>& progress) {
    if (!threads) threads = std::max(1u, std::thread::hardware_concurrency() - 1);
    threads = unsigned(std::min<size_t>(threads, count));
    if (threads <= 1) { for (size_t i = 0; i < count; ++i) { work(i); if (progress) progress(i + 1); } return; }
    std::atomic<size_t> next{0}, done{0};
    std::vector<std::thread> pool;
    for (unsigned i = 0; i < threads; ++i) pool.emplace_back([&] { for (size_t at; (at = next++) < count;) { work(at); ++done; } });
    while (done < count) { if (progress) progress(done); std::this_thread::sleep_for(std::chrono::milliseconds(count > 64 ? 15 : 1)); }
    for (auto& thread : pool) thread.join();
    if (progress) progress(count);
}

struct Bytes {   // big-endian reads that throw at the end of the data
    std::span<const uint8_t> data;
    std::span<const uint8_t> take(size_t at, size_t size) const { if (at > data.size() || size > data.size() - at) throw std::runtime_error("truncated"); return data.subspan(at, size); }
    uint32_t u16(size_t at) const { const auto b = take(at, 2); return uint32_t(b[0]) << 8 | b[1]; }
    uint32_t u32(size_t at) const { return u16(at) << 16 | u16(at + 2); }
};
void add(std::vector<DiscPicture>& out, std::set<std::string>& seen, uint32_t width, uint32_t height, uint32_t format, const Bytes& file, size_t at, std::vector<DiscPicture::Sign> signs = {}) {
    const gx::TextureDesc desc{width, height, gx::TextureFormat(format), 1};
    const auto pixels = std::as_bytes(file.take(at, gx::encoded_texture_size(desc)));
    auto key = gx::texture_key(desc, pixels, {}, false);
    if (!key.empty() && seen.insert(key).second) out.push_back({std::move(key), desc, {pixels.begin(), pixels.end()}, std::move(signs)});
}
void add_tpl(std::vector<DiscPicture>& out, std::set<std::string>& seen, const Bytes& file) {
    for (uint32_t i = 0, count = file.u32(4), table = file.u32(8); i < count; ++i) {
        const size_t header = file.u32(table + i * 8);
        add(out, seen, file.u16(header + 2), file.u16(header), file.u32(header + 4), file, file.u32(header + 8));
    }
}
// Where the font keeps the signs that are no letters: character code -> cell number.
std::vector<std::pair<uint32_t, uint32_t>> font_signs(const Bytes& file) {
    std::vector<std::pair<uint32_t, uint32_t>> out;
    const auto found = [&](uint32_t code, uint32_t cell) { if (cell != 0xFFFF && has_font_sign(code)) out.push_back({code, cell}); };
    for (size_t at = file.u16(12), i = 0, count = file.u16(14); i < count; at += file.u32(at + 4), ++i) {
        if (file.u32(at) != 0x434D4150) continue;   // CMAP
        const uint32_t first = file.u16(at + 8), last = file.u16(at + 10), method = file.u16(at + 12);
        if (method == 0) for (uint32_t c = first; c <= last; ++c) found(c, file.u16(at + 20) + c - first);
        else if (method == 1) for (uint32_t c = first; c <= last; ++c) found(c, file.u16(at + 20 + (c - first) * 2));
        else for (uint32_t k = 0; k < file.u16(at + 20); ++k) found(file.u16(at + 22 + k * 4), file.u16(at + 24 + k * 4));
    }
    return out;
}
void add_font(std::vector<DiscPicture>& out, std::set<std::string>& seen, const Bytes& file) {
    const auto cells = font_signs(file);
    for (size_t at = file.u16(12), i = 0, count = file.u16(14); i < count; at += file.u32(at + 4), ++i) {
        if (file.u32(at) != 0x54474C50) continue;   // TGLP: the sheets
        const uint32_t cell = file.u16(at + 8), wide = cell >> 8, high = cell & 0xFF, across = file.u16(at + 20), down = file.u16(at + 22), width = file.u16(at + 24), height = file.u16(at + 26);
        for (uint32_t sheet = 0; sheet < file.u16(at + 16); ++sheet) {
            std::vector<DiscPicture::Sign> signs;
            for (const auto& [code, number] : cells) if (across && down && number / (across * down) == sheet) {
                const uint32_t place = number % (across * down), x = place % across * (wide + 1) + 1, y = place / across * (high + 1) + 1;   // a pixel is free around every cell
                if (x + wide <= width && y + high <= height) signs.push_back({x, y, wide, high, code});
            }
            add(out, seen, width, height, file.u16(at + 18), file, file.u32(at + 28) + size_t(sheet) * file.u32(at + 12), std::move(signs));
        }
    }
}
std::vector<uint8_t> read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

// The next mip level: a 2x2 box, the colour weighted by alpha.
gx::TextureLevel half(const gx::TextureLevel& from) {
    gx::TextureLevel to{std::max(1u, from.width / 2), std::max(1u, from.height / 2), {}};
    to.rgba.resize(size_t(to.width) * to.height * 4);
    for (uint32_t y = 0; y < to.height; ++y) for (uint32_t x = 0; x < to.width; ++x) {
        uint32_t weighted[3] = {}, plain[3] = {}, alpha = 0;
        for (uint32_t i = 0; i < 4; ++i) {
            const uint8_t* p = &from.rgba[(size_t(std::min(2 * y + i / 2, from.height - 1)) * from.width + std::min(2 * x + i % 2, from.width - 1)) * 4];
            for (int c = 0; c < 3; ++c) { weighted[c] += uint32_t(p[c]) * p[3]; plain[c] += p[c]; }
            alpha += p[3];
        }
        uint8_t* o = &to.rgba[(size_t(y) * to.width + x) * 4];
        for (int c = 0; c < 3; ++c) o[c] = uint8_t(alpha ? (weighted[c] + alpha / 2) / alpha : (plain[c] + 2) / 4);
        o[3] = uint8_t((alpha + 2) / 4);
    }
    return to;
}
// Transparent texels take the colour of the letters near them, else the GPU's filter mixes black into every edge.
void bleed(std::vector<gx::TextureLevel>& levels) {
    for (size_t i = levels.size() - 1; i-- > 0;) {
        auto& level = levels[i]; const auto& coarse = levels[i + 1];
        for (uint32_t y = 0; y < level.height; ++y) for (uint32_t x = 0; x < level.width; ++x)
            if (uint8_t* p = &level.rgba[(size_t(y) * level.width + x) * 4]; !p[3])
                std::memcpy(p, &coarse.rgba[(size_t(std::min(y / 2, coarse.height - 1)) * coarse.width + std::min(x / 2, coarse.width - 1)) * 4], 3);
    }
}
void write_dds(const std::filesystem::path& path, const std::vector<gx::TextureLevel>& levels, unsigned threads) {
    uint32_t header[37] = {};   // as tools/texture_convert writes it; gx::load_dds reads it
    header[0] = 0x20534444; header[1] = 124; header[2] = 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000;
    header[3] = levels[0].height; header[4] = levels[0].width; header[5] = uint32_t(gx::bc7_level_size(levels[0].width, levels[0].height)); header[7] = uint32_t(levels.size());
    header[19] = 32; header[20] = 4; header[21] = 0x30315844; header[27] = 0x401008; header[32] = 98; header[33] = 3; header[35] = 1;
    size_t size = 0;
    struct Row { const gx::TextureLevel* level; uint32_t y; size_t at; };
    std::vector<Row> rows;
    for (const auto& level : levels) for (uint32_t y = 0; y < level.height; y += 4) { rows.push_back({&level, y, size}); size += size_t((level.width + 3) / 4) * 16; }
    std::vector<uint8_t> blocks(size);
    parallel(rows.size(), threads, [&](size_t i) {
        const auto [level, y, at] = rows[i];
        for (uint32_t x = 0; x < level->width; x += 4) {
            uint8_t px[64];
            for (uint32_t k = 0; k < 16; ++k) std::memcpy(px + k * 4, &level->rgba[(size_t(std::min(y + k / 4, level->height - 1)) * level->width + std::min(x + k % 4, level->width - 1)) * 4], 4);
            bc7_encode_block(px, &blocks[at + size_t(x / 4) * 16]);
        }
    }, {});
    auto temporary = path; temporary += "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp";   // two games started at once each write their own
    {
        std::ofstream file(temporary, std::ios::binary);
        file.write(reinterpret_cast<const char*>(header), sizeof header); file.write(reinterpret_cast<const char*>(blocks.data()), std::streamsize(blocks.size()));
        if (!file.flush()) throw std::runtime_error("cannot write the enlarged picture");
    }
    std::filesystem::rename(temporary, path);
}
} // namespace

const ArtUpscaler& ArtUpscaler::builtin() { static const ArtUpscaler model({art::lettering_model, art::lettering_model_size}); return model; }

ArtUpscaler::ArtUpscaler(std::span<const unsigned char> model) {
    size_t at = 0;
    const auto take = [&](void* to, size_t size) { if (size > model.size() - at) throw std::runtime_error("the upscaler's model is truncated"); std::memcpy(to, model.data() + at, size); at += size; };
    uint32_t head[3]; take(head, sizeof head);   // little-endian, as every machine the port runs on
    if (head[0] != 0x31505555 || !head[1] || head[1] > 256 || head[2] > 64) throw std::runtime_error("not an upscaler model");
    channels_ = int(head[1]); blocks_ = int(head[2]);
    const int count = 2 * blocks_ + 3;
    reach_ = count;
    for (int i = 0; i < count; ++i) {   // head, blocks, join, tail
        Conv conv{i ? channels_ : 4, i == count - 1 ? 4 * kScale * kScale : channels_, {}, {}};
        const int stride = (conv.out + kLanes - 1) / kLanes * kLanes;
        conv.bias.resize(size_t(stride)); conv.weights.resize(size_t(9) * conv.in * stride);
        std::vector<float> scale(size_t(conv.out)); std::vector<int8_t> packed(size_t(conv.out) * conv.in * 9);
        take(scale.data(), scale.size() * 4); take(conv.bias.data(), size_t(conv.out) * 4); take(packed.data(), packed.size());
        for (int o = 0; o < conv.out; ++o) for (int c = 0; c < conv.in; ++c) for (int k = 0; k < 9; ++k)
            conv.weights[(size_t(k) * conv.in + c) * stride + o] = packed[(size_t(o) * conv.in + c) * 9 + k] * scale[size_t(o)];
        convs_.push_back(std::move(conv));
    }
    char text[24]; std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(gx::xxh64(std::as_bytes(model))));
    id_ = text;
}

namespace {
using Lanes = float __attribute__((vector_size(64)));   // 16 floats; the compiler splits them into the machine's registers
// The sums of N x 16 output channels for one pixel. Three groups at once: enough independent additions to keep the processor busy.
template <int N> void pixel(const float* bias, const float* const* near, const float* const* weights, int count, int in, int stride, float* out) {
    Lanes sum[N];
    std::memcpy(sum, bias, sizeof sum);
    for (int k = 0; k < count; ++k) {
        const float* w = weights[k];
        for (int c = 0; c < in; ++c, w += stride) {
            const float v = near[k][c];
            for (int n = 0; n < N; ++n) { Lanes a; std::memcpy(&a, w + n * 16, sizeof a); sum[n] += a * v; }
        }
    }
    std::memcpy(out, sum, sizeof sum);
}
} // namespace

// A 3x3 convolution over interleaved channels; outside the picture counts as zero (tile() keeps that away from what it returns).
void ArtUpscaler::run(const Conv& conv, const float* from, float* to, int width, int height, bool relu) const {
    static_assert(kLanes == 16);
    const int stride = (conv.out + kLanes - 1) / kLanes * kLanes;
    std::vector<float> sums(static_cast<size_t>(stride));
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
        const float* near[9]; const float* weights[9]; int count = 0;
        for (int k = 0; k < 9; ++k) {
            const int nx = x + k % 3 - 1, ny = y + k / 3 - 1;
            if (nx < 0 || ny < 0 || nx >= width || ny >= height) continue;
            near[count] = from + (size_t(ny) * width + nx) * conv.in;
            weights[count++] = conv.weights.data() + size_t(k) * conv.in * stride;
        }
        for (int lane = 0; lane < stride;) {
            const float* w[9]; for (int k = 0; k < count; ++k) w[k] = weights[k] + lane;
            if (stride - lane >= 48) { pixel<3>(&conv.bias[size_t(lane)], near, w, count, conv.in, stride, &sums[size_t(lane)]); lane += 48; }
            else { pixel<1>(&conv.bias[size_t(lane)], near, w, count, conv.in, stride, &sums[size_t(lane)]); lane += 16; }
        }
        float* out = to + (size_t(y) * width + x) * conv.out;
        for (int o = 0; o < conv.out; ++o) out[o] = relu ? std::max(0.f, sums[size_t(o)]) : sums[size_t(o)];
    }
}

// Enlarges the tile at x0, y0. `input` is the whole picture, colour multiplied by alpha, 0..1.
void ArtUpscaler::tile(const std::vector<float>& input, int width, int height, int x0, int y0, uint8_t* out) const {
    const int side_x = std::min(kTile, width - x0), side_y = std::min(kTile, height - y0), w = side_x + 2 * reach_, h = side_y + 2 * reach_;
    std::vector<float> in(size_t(w) * h * 4);
    bool flat = true;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        float* p = &in[(size_t(y) * w + x) * 4];
        std::memcpy(p, &input[(size_t(std::clamp(y0 + y - reach_, 0, height - 1)) * width + std::clamp(x0 + x - reach_, 0, width - 1)) * 4], 16);
        flat = flat && !std::memcmp(p, in.data(), 16);
    }
    std::vector<float> large;
    if (!flat) {   // most of a start-up screen is plain black: nothing to compute
        const size_t size = size_t(w) * h * channels_;
        std::vector<float> centred(in.size()), first(size), now, a(size), b(size);
        for (size_t i = 0; i < in.size(); ++i) centred[i] = in[i] - .5f;
        run(convs_[0], centred.data(), first.data(), w, h, false);
        now = first;
        for (int i = 0; i < blocks_; ++i) {
            run(convs_[size_t(1 + 2 * i)], now.data(), a.data(), w, h, true);
            run(convs_[size_t(2 + 2 * i)], a.data(), b.data(), w, h, false);
            for (size_t k = 0; k < size; ++k) now[k] += b[k];
        }
        run(convs_[convs_.size() - 2], now.data(), a.data(), w, h, false);
        for (size_t k = 0; k < size; ++k) first[k] += a[k];
        large.resize(size_t(w) * h * 4 * kScale * kScale);
        run(convs_.back(), first.data(), large.data(), w, h, false);
    }
    for (int y = 0; y < side_y * kScale; ++y) for (int x = 0; x < side_x * kScale; ++x) {
        float v[4];
        if (flat) std::memcpy(v, in.data(), 16);
        else {
            const int lx = x + reach_ * kScale, ly = y + reach_ * kScale;
            const float fx = (float(lx) + .5f) / kScale - .5f, fy = (float(ly) + .5f) / kScale - .5f, tx = fx - std::floor(fx), ty = fy - std::floor(fy);
            const float* p = &in[(size_t(fy) * w + size_t(fx)) * 4];
            const float* change = &large[(size_t(ly / kScale) * w + lx / kScale) * 4 * kScale * kScale];
            for (int c = 0; c < 4; ++c) {
                const float top = p[c] * (1 - tx) + p[c + 4] * tx, bottom = p[c + w * 4] * (1 - tx) + p[c + w * 4 + 4] * tx;
                v[c] = std::clamp(top * (1 - ty) + bottom * ty + change[c * kScale * kScale + ly % kScale * kScale + lx % kScale], 0.f, 1.f);
            }
        }
        uint8_t* o = out + (size_t(y0 * kScale + y) * width * kScale + x0 * kScale + x) * 4;
        o[3] = uint8_t(std::lround(v[3] * 255));
        for (int c = 0; c < 3; ++c) o[c] = o[3] ? uint8_t(std::lround(std::min(1.f, v[c] / v[3]) * 255)) : 0;
    }
}

gx::TextureLevel ArtUpscaler::enlarge(const gx::TextureLevel& picture, unsigned threads, const Progress& progress) const {
    const int width = int(picture.width), height = int(picture.height);
    gx::TextureLevel result{picture.width * kScale, picture.height * kScale, {}};
    result.rgba.resize(size_t(result.width) * result.height * 4);
    std::vector<float> input(picture.rgba.size());
    bool opaque = true;
    for (size_t i = 0; i < input.size(); i += 4) {
        const float alpha = picture.rgba[i + 3] / 255.f;
        for (int c = 0; c < 3; ++c) input[i + c] = picture.rgba[i + c] / 255.f * alpha;
        input[i + 3] = alpha; opaque = opaque && picture.rgba[i + 3] == 255;
    }
    const int across = (width + kTile - 1) / kTile, down = (height + kTile - 1) / kTile;
    const size_t tiles = size_t(across) * down;
    parallel(tiles, threads, [&](size_t i) { tile(input, width, height, int(i) % across * kTile, int(i) / across * kTile, result.rgba.data()); }, [&](size_t done) { if (progress) progress(done, tiles); });
    if (opaque) for (size_t i = 3; i < result.rgba.size(); i += 4) result.rgba[i] = 255;
    return result;
}

std::vector<DiscPicture> disc_lettering(const std::filesystem::path& disc) {
    std::vector<DiscPicture> out;
    std::set<std::string> seen;
    std::error_code error;
    const auto each = [&](const std::filesystem::path& folder, auto&& read) {
        std::vector<std::filesystem::path> files;
        for (std::filesystem::directory_iterator it(folder, error), last; !error && it != last; it.increment(error)) files.push_back(it->path());
        std::sort(files.begin(), files.end());
        for (const auto& path : files) try { read(path, path.filename().string()); }
            catch (const std::exception& e) { std::fprintf(stderr, "[lettering] %s skipped: %s\n", path.filename().string().c_str(), e.what()); }
    };
    each(disc / "Data" / "layout", [&](const std::filesystem::path& path, const std::string& name) {
        const bool start = name.starts_with("atract_"), title = name.starts_with("title");
        if ((!start && !title) || !name.ends_with(".arc")) return;
        std::string why;
        const auto archive = mods::U8Archive::parse(read_file(path), why);
        if (!archive) throw std::runtime_error(why);
        for (const auto& member : archive->files())
            if (start ? member.ends_with("AS100.tpl") || member.ends_with("AS110.tpl") : member.ends_with("title_logo.tpl")) add_tpl(out, seen, {archive->file(member)});
    });
    for (const char* font : {"font0", "font1", "font2"}) each(disc / "Data" / "sysres" / font, [&](const std::filesystem::path& path, const std::string& name) {
        if (!name.starts_with("utf8_") || !name.ends_with(".brfnt") || name == "utf8_J.brfnt") return;   // the Japanese font is ten times the size
        const auto data = read_file(path);
        add_font(out, seen, {data});
    });
    return out;
}

size_t enlarge_disc_lettering(const std::filesystem::path& disc, const std::filesystem::path& folder, const ArtUpscaler::Progress& progress) {
    const auto& model = ArtUpscaler::builtin();
    const auto finished = folder / ("complete-" + model.id() + "-1");   // the number: the drawing around the network (the signs)
    std::error_code error;
    if (std::filesystem::exists(finished, error)) return 0;
    const auto started = std::chrono::steady_clock::now();
    const auto pictures = disc_lettering(disc);
    if (pictures.empty()) return 0;
    std::filesystem::create_directories(folder);
    // Another model's pictures: made again. Only names this function writes.
    for (std::filesystem::directory_iterator it(folder, error), last; !error && it != last; it.increment(error))
        if (const auto name = it->path().filename().string(); name.starts_with("complete-")) {
            std::vector<std::filesystem::path> old{it->path()};
            for (const auto& entry : std::filesystem::directory_iterator(folder)) if (entry.path().filename().string().starts_with("tex1_")) old.push_back(entry.path());
            for (const auto& path : old) std::filesystem::remove(path, error);
            break;
        }
    std::atomic<size_t> made{0}, finished_pixels{0}; std::atomic<bool> complete{true};
    size_t total = 0;
    const auto pixels_of = [&](const DiscPicture& picture) { return size_t(picture.desc.width) * picture.desc.height; };
    for (const auto& picture : pictures) total += pixels_of(picture);
    const auto make = [&](const DiscPicture& picture, unsigned threads, const ArtUpscaler::Progress& report) {
        const auto path = folder / ("tex1_" + picture.key + ".dds");
        std::error_code missing;
        if (!std::filesystem::exists(path, missing)) try {
            const auto pixels = gx::decode_texture(picture.desc, picture.pixels);
            std::vector<gx::TextureLevel> levels{model.enlarge(pixels.levels.front(), threads, report)};
            for (const auto& sign : picture.signs)
                draw_font_sign(sign.code, &levels[0].rgba[(size_t(sign.y) * levels[0].width + sign.x) * kScale * 4], int(sign.width) * kScale, int(sign.height) * kScale, levels[0].width);
            while (levels.back().width > 1 || levels.back().height > 1) { auto next = half(levels.back()); levels.push_back(std::move(next)); }
            bleed(levels);
            write_dds(path, levels, threads);
            ++made;
        } catch (const std::exception& e) { complete = false; std::fprintf(stderr, "[lettering] %s skipped: %s\n", picture.key.c_str(), e.what()); }
        finished_pixels += pixels_of(picture);
    };
    // The start-up screens one by one, each on every core; then the many small sheets, one core each.
    std::vector<const DiscPicture*> small;
    for (const auto& picture : pictures) {
        if (pixels_of(picture) < 100000) { small.push_back(&picture); continue; }
        const size_t before = finished_pixels;
        make(picture, 0, [&](size_t done, size_t tiles) { if (progress) progress(before + pixels_of(picture) * done / tiles, total); });
    }
    if (!small.empty()) parallel(small.size(), 0, [&](size_t i) { make(*small[i], 1, {}); }, [&](size_t) { if (progress) progress(finished_pixels, total); });
    if (complete) std::ofstream(finished) << made.load() << "\n";
    std::fprintf(stderr, "[lettering] %zu of %zu pictures enlarged in %.1f s\n", made.load(), pictures.size(), std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count());
    return made;
}
} // namespace uc
