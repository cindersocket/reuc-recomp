#include "check.h"
#include "movie_player.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <random>
#include <thread>

// tests/data/counting.ivf: 60 grey pictures of 64x48; the brightness is 20 + 4 * (number % 50), so a wrong picture gives itself away.
namespace {
constexpr uint32_t kPictures = 60;
std::array<uint8_t, 768> tone;   // the game's colour tables
bool right(const gx::TexturePixels& pixels, uint32_t number) {
    const auto& level = pixels.levels.at(0);
    const int seen = level.rgba[(24 * 64 + 32) * 4], y = 20 + 4 * int(number % 50);
    const auto [low, high] = std::minmax({tone[y - 1], tone[y], tone[y + 1]});
    return level.width == 64 && level.height == 48 && pixels.desc_width == 640 && seen >= low && seen <= high && level.rgba[3] == 255;
}
} // namespace

int main(int argc, char** argv) {
    CHECK(argc == 2);
    for (int k = 0; k < 768; ++k) tone[k] = uint8_t(k);
    std::ifstream in(argv[1], std::ios::binary);
    const std::string movie((std::istreambuf_iterator<char>(in)), {});
    CHECK(movie.size() > 1000);
    const auto folder = std::filesystem::temp_directory_path() / ("uc-movie-player-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(folder);
    const auto write = [&](const char* name, const std::string& data) { std::ofstream(folder / name, std::ios::binary) << data; };
    write("good-100.ivf", movie);
    {
        uc::MoviePlayer player(folder);
        CHECK(!player.picture(0, tone));                       // nothing opened
        player.open("good", 101); CHECK(!player.picture(0, tone));   // another file of that name (a mod's)
        player.open("good", 100); player.open("good", 100);
        for (uint32_t n = 0; n < kPictures; ++n) {       // at the game's pace every picture is there, shown twice or not
            const auto pixels = player.picture(n, tone); CHECK(pixels && right(*pixels, n)); CHECK(player.picture(n, tone) == pixels);
        }
        CHECK(!player.picture(kPictures, tone));               // after the end: the game's own
        std::mt19937 random(20261225);
        uint32_t shown = 0, asked = 0;
        for (int round = 0; round < 60; ++round) {       // openings, skipped pictures, rewinds, pauses: never a wrong picture
            if (random() % 3 == 0) player.open("good", 100);
            else if (random() % 8 == 0) { player.open("none", 1); CHECK(!player.picture(0, tone)); player.open("good", 100); }
            if (random() % 6 == 0) { const int gain = 128 + int(random() % 128); for (int k = 0; k < 256; ++k) tone[k] = uint8_t(k * gain / 255); }   // other colours
            for (uint32_t n = random() % 2 ? 0 : random() % kPictures; n < kPictures && random() % 40; n += random() % 5 ? 1 : random() % 9) {
                const auto pixels = player.picture(n, tone); ++asked;
                if (pixels) { ++shown; CHECK(right(*pixels, n)); }
                if (random() % 30 == 0) std::this_thread::sleep_for(std::chrono::milliseconds(random() % 5));
            }
        }
        std::printf("random play: %u of %u pictures shown\n", shown, asked);
        CHECK(shown * 10 > asked * 9);
        for (int round = 0; round < 60; ++round) {       // damaged files: no crash, no endless wait
            auto broken = movie;
            if (random() % 3 == 0) broken.resize(random() % broken.size());
            else for (uint32_t k = random() % 8 + 1; k--;) broken[random() % broken.size()] = char(random());
            const auto name = "broken" + std::to_string(round);
            write((name + "-7.ivf").c_str(), broken);
            player.open(name, 7);
            for (uint32_t n = 0; n < kPictures; n += 1 + random() % 20) player.picture(n, tone);
        }
    }
    std::filesystem::remove_all(folder);
    std::puts("test_movie_player ok");
}
