#include "art_upscaler.h"
#include "bc7.h"
#include "check.h"
#include "font_signs.h"
#include "texture_replacement.h"
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>

// Made-up pictures only: random hard-edged shapes drawn at the large size and shrunk, so the right answer is known.
namespace {
using Level = gx::TextureLevel;
Level shapes(std::mt19937& random, uint32_t width, uint32_t height, bool transparent) {
    const auto pick = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(random); };
    Level large{width * 4, height * 4, std::vector<uint8_t>(size_t(width) * height * 64)};
    if (!transparent) for (size_t i = 3; i < large.rgba.size(); i += 4) large.rgba[i] = 255;
    for (int shape = 0; shape < 14; ++shape) {
        const float x = pick(0, float(large.width)), y = pick(0, float(large.height)), angle = pick(0, 3.14f), a = pick(20, 160), b = pick(16, 60);
        const bool round = random() % 2; const uint8_t colour[3] = {uint8_t(random()), uint8_t(random()), uint8_t(random() | 128)};
        for (uint32_t j = 0; j < large.height; ++j) for (uint32_t i = 0; i < large.width; ++i) {
            const float dx = float(i) - x, dy = float(j) - y, u = (dx * std::cos(angle) + dy * std::sin(angle)) / a, v = (dy * std::cos(angle) - dx * std::sin(angle)) / b;
            if (round ? u * u + v * v > 1 : std::max(std::fabs(u), std::fabs(v)) > 1) continue;
            uint8_t* p = &large.rgba[(size_t(j) * large.width + i) * 4];
            std::memcpy(p, colour, 3); p[3] = 255;
        }
    }
    return large;
}
Level shrink(const Level& large) {   // 4x4 averages, the colour weighted by alpha
    Level small{large.width / 4, large.height / 4, std::vector<uint8_t>(large.rgba.size() / 16)};
    for (uint32_t y = 0; y < small.height; ++y) for (uint32_t x = 0; x < small.width; ++x) {
        uint32_t sum[4] = {};
        for (uint32_t k = 0; k < 16; ++k) { const uint8_t* p = &large.rgba[(size_t(y * 4 + k / 4) * large.width + x * 4 + k % 4) * 4]; for (int c = 0; c < 3; ++c) sum[c] += uint32_t(p[c]) * p[3]; sum[3] += p[3]; }
        uint8_t* o = &small.rgba[(size_t(y) * small.width + x) * 4];
        for (int c = 0; c < 3; ++c) o[c] = uint8_t(sum[3] ? sum[c] / sum[3] : 0);
        o[3] = uint8_t(sum[3] / 16);
    }
    return small;
}
double error(const Level& a, const Level& b) {   // of what is seen: colour times alpha, and alpha
    CHECK(a.width == b.width && a.height == b.height && a.rgba.size() == b.rgba.size());
    double sum = 0;
    for (size_t i = 0; i < a.rgba.size(); i += 4) {
        for (int c = 0; c < 3; ++c) sum += std::abs(int(a.rgba[i + c]) * a.rgba[i + 3] - int(b.rgba[i + c]) * b.rgba[i + 3]) / 255.;
        sum += std::abs(int(a.rgba[i + 3]) - int(b.rgba[i + 3]));
    }
    return sum / double(a.rgba.size());
}
Level repeat(const Level& small) {
    Level out{small.width * 4, small.height * 4, std::vector<uint8_t>(small.rgba.size() * 16)};
    for (uint32_t y = 0; y < out.height; ++y) for (uint32_t x = 0; x < out.width; ++x) std::memcpy(&out.rgba[(size_t(y) * out.width + x) * 4], &small.rgba[(size_t(y / 4) * small.width + x / 4) * 4], 4);
    return out;
}
void be(std::vector<uint8_t>& out, uint32_t value, int bytes) { while (bytes--) out.push_back(uint8_t(value >> (bytes * 8))); }
} // namespace

int main() {
    const auto& model = uc::ArtUpscaler::builtin();
    std::mt19937 random(7);

    // Sharper than the picture it was given, opaque stays opaque, and the number of threads changes nothing.
    for (const bool transparent : {false, true}) {
        const auto large = shapes(random, 150, 110, transparent), small = shrink(large);
        const auto result = model.enlarge(small);
        const double plain = error(repeat(small), large), sharp = error(result, large);
        std::printf("transparent %d: repeated pixels %.2f, enlarged %.2f\n", transparent, plain, sharp);
        CHECK(sharp < plain * .75);
        CHECK(model.enlarge(small, 1).rgba == result.rgba);
        if (!transparent) for (size_t i = 3; i < result.rgba.size(); i += 4) CHECK(result.rgba[i] == 255);
    }
    // A plain picture stays plain: the network has nothing of its own to add.
    for (int i = 0; i < 20; ++i) {
        const uint8_t colour[4] = {uint8_t(random()), uint8_t(random()), uint8_t(random()), 255};
        Level small{40, 24, std::vector<uint8_t>(40 * 24 * 4)};
        for (size_t p = 0; p < small.rgba.size(); p += 4) std::memcpy(&small.rgba[p], colour, 4);
        CHECK(model.enlarge(small).rgba == repeat(small).rgba);
    }
    // Damaged weights are refused.
    const std::vector<unsigned char> junk(64, 0x55);
    bool refused = false;
    try { uc::ArtUpscaler bad(junk); } catch (const std::runtime_error&) { refused = true; }
    CHECK(refused);

    // The signs at random sizes: each has white and black, ends inside its cell and looks like no other.
    std::vector<uint32_t> signs;
    for (uint32_t code = 0; code < 0x10000; ++code) if (uc::has_font_sign(code)) signs.push_back(code);
    CHECK(signs.size() == 11);
    for (int round = 0; round < 6; ++round) {
        const int width = 26 * (1 + int(random() % 8)), height = 32 * width / 26, stride = width + int(random() % 9);
        std::vector<std::vector<uint8_t>> drawn;
        for (const uint32_t code : signs) {
            std::vector<uint8_t> cell(size_t(stride) * height * 4, 0x77);
            uc::draw_font_sign(code, cell.data(), width, height, size_t(stride));
            size_t white = 0, black = 0;
            for (int y = 0; y < height; ++y) for (int x = 0; x < stride; ++x) {
                const uint8_t* p = &cell[(size_t(y) * stride + x) * 4];
                if (x >= width) { CHECK(p[0] == 0x77 && p[3] == 0x77); continue; }
                white += p[3] > 200 && p[0] > 200; black += p[3] > 200 && p[0] < 50;
                if (!y || y == height - 1) CHECK(p[3] == 0);   // neither cut off above nor below
                if (!x || x == width - 1) CHECK(p[0] < 50 || p[3] < 50);   // no white at the sides
            }
            CHECK(white * 20 > size_t(width) * height && black * 20 > size_t(width) * height);
            for (const auto& other : drawn) { size_t differ = 0; for (size_t i = 0; i < cell.size(); i += 4) differ += std::abs(cell[i] * cell[i + 3] - other[i] * other[i + 3]) > 20000; CHECK(differ * 50 > size_t(width) * height); }
            drawn.push_back(std::move(cell));
        }
    }

    // The whole way for a made-up font on a made-up disc: found, enlarged, stored, and picked up as the replacement of the game's sheet; the second start does nothing.
    const auto root = std::filesystem::temp_directory_path() / ("uc_lettering_" + std::to_string(random()) + std::to_string(std::random_device{}()));
    const auto fonts = root / "disc" / "Data" / "sysres" / "font0", folder = root / "made";
    std::filesystem::create_directories(fonts);
    const auto small = shrink(shapes(random, 64, 32, true));
    std::vector<uint8_t> sheet;   // IA4 in 8x4 blocks
    for (uint32_t y = 0; y < 32; y += 4) for (uint32_t x = 0; x < 64; x += 8) for (uint32_t k = 0; k < 32; ++k) { const uint8_t* p = &small.rgba[(size_t(y + k / 8) * 64 + x + k % 8) * 4]; sheet.push_back(uint8_t((p[3] & 0xF0) | p[0] >> 4)); }
    std::vector<uint8_t> font{'R', 'F', 'N', 'T'};
    be(font, 0xFEFF, 2); be(font, 0x104, 2); be(font, uint32_t(72 + sheet.size()), 4); be(font, 16, 2); be(font, 2, 2);
    be(font, 0x54474C50, 4); be(font, uint32_t(32 + sheet.size()), 4); be(font, 0x1A1E0000, 4); be(font, uint32_t(sheet.size()), 4);   // one cell of 26x30
    for (const uint32_t v : {1u, 2u, 1u, 1u, 64u, 32u}) be(font, v, 2);
    be(font, 48, 4);
    CHECK(font.size() == 48);
    font.insert(font.end(), sheet.begin(), sheet.end());
    const uint32_t code = signs[random() % signs.size()], method = random() % 3;
    be(font, 0x434D4150, 4); be(font, 24 + 2, 4); be(font, code, 2); be(font, code, 2); be(font, method, 2); be(font, 0, 2); be(font, 0, 4);   // the cell holds a sign, in any of the three kinds of table
    if (method == 2) { be(font, 1, 2); be(font, code, 2); }
    be(font, 0, 2);
    std::ofstream(fonts / "utf8_T.brfnt", std::ios::binary).write(reinterpret_cast<const char*>(font.data()), std::streamsize(font.size()));
    std::ofstream(fonts / "utf8_U.brfnt", std::ios::binary).write(reinterpret_cast<const char*>(font.data()), 40);   // a damaged one is passed over
    size_t last = 0;
    CHECK(uc::enlarge_disc_lettering(root / "disc", folder, [&](size_t done, size_t total) { CHECK(done >= last && done <= total && total == 64 * 32); last = done; }) == 1);
    CHECK(last == 64 * 32);
    CHECK(uc::enlarge_disc_lettering(root / "disc", folder) == 0);
    gx::TextureReplacements table;
    CHECK(table.load_index(folder) == 1);
    const auto found = table.find({64, 32, gx::TextureFormat::ia4, 1}, std::as_bytes(std::span(sheet)), {});
    CHECK(found.has_value());
    const auto stored = gx::load_dds(found->path);
    CHECK(stored.bc7 && stored.levels.size() == 9 && stored.levels[0].width == 256 && stored.levels[0].height == 128);
    {   // the port's own sign is in its cell, not the enlarged one
        std::vector<uint8_t> wanted(26 * 4 * 30 * 4 * 4); uc::draw_font_sign(code, wanted.data(), 26 * 4, 30 * 4, 26 * 4);
        std::vector<uint8_t> pixels(256 * 128 * 4);
        for (size_t block = 0; block < 64 * 32; ++block) {
            uint8_t texels[64]; CHECK(uc::bc7_decode_block(&stored.levels[0].rgba[block * 16], texels));
            for (size_t row = 0; row < 4; ++row) std::memcpy(&pixels[((block / 64 * 4 + row) * 256 + block % 64 * 4) * 4], texels + row * 16, 16);
        }
        size_t differ = 0;
        for (size_t y = 0; y < 30 * 4; ++y) for (size_t x = 0; x < 26 * 4; ++x) { const uint8_t* a = &pixels[((y + 4) * 256 + x + 4) * 4]; const uint8_t* b = &wanted[(y * 26 * 4 + x) * 4]; differ += std::abs(a[3] - b[3]) > 60 || std::abs(a[0] * a[3] - b[0] * b[3]) > 60 * 255; }
        CHECK(differ < 26 * 4 * 30 * 4 / 50);
    }
    // Pictures of another version of the network are replaced.
    for (const auto& entry : std::filesystem::directory_iterator(folder)) if (entry.path().filename().string().starts_with("complete-")) { std::filesystem::rename(entry.path(), folder / "complete-0"); break; }
    CHECK(uc::enlarge_disc_lettering(root / "disc", folder) == 1);
    CHECK(!std::filesystem::exists(folder / "complete-0"));
    std::filesystem::remove_all(root);
}
