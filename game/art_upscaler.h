#pragma once
#include "gx_textures.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace uc {
// A small neural network (EDSR) that draws a picture four times as large with sharp edges. It was trained on made-up logos and letters only
// (tools/art_upscaler), so it knows what edges look like and no picture of the game.
class ArtUpscaler {
public:
    using Progress = std::function<void(size_t done, size_t total)>;   // on the calling thread
    static const ArtUpscaler& builtin();
    explicit ArtUpscaler(std::span<const unsigned char> model);   // the file tools/art_upscaler/export.py writes; throws std::runtime_error
    const std::string& id() const { return id_; }                 // changes with the weights
    // RGBA8 in and out. Uses up to `threads` threads (0: one less than the machine has).
    gx::TextureLevel enlarge(const gx::TextureLevel& picture, unsigned threads = 0, const Progress& progress = {}) const;
private:
    struct Conv { int in = 0, out = 0; std::vector<float> weights, bias; };   // weights: [neighbour 0..8][in][out rounded up to kLanes]
    static constexpr int kLanes = 16;
    void run(const Conv& conv, const float* from, float* to, int width, int height, bool relu) const;
    void tile(const std::vector<float>& input, int width, int height, int x0, int y0, uint8_t* out) const;
    int channels_ = 0, blocks_ = 0, reach_ = 0;   // reach_: how far a pixel of the input can influence the output
    std::vector<Conv> convs_;
    std::string id_;
};

struct DiscPicture {
    struct Sign { uint32_t x, y, width, height, code; };   // a cell of a font sheet that is no letter: the port draws its own (font_signs.h)
    std::string key; gx::TextureDesc desc; std::vector<std::byte> pixels; std::vector<Sign> signs;   // key as gx::texture_key gives it
};
// The game's low-resolution lettering in the player's own files: the start-up and title logos and the two text fonts. `disc` is DATA/files.
std::vector<DiscPicture> disc_lettering(const std::filesystem::path& disc);

// Enlarges every picture of disc_lettering that `folder` does not have yet and keeps each as tex1_<key>.dds there (BC7, for gx::TextureReplacements).
// Nothing is read or computed when the folder is complete. Returns how many were made; a picture that fails is reported on stderr and skipped.
size_t enlarge_disc_lettering(const std::filesystem::path& disc, const std::filesystem::path& folder, const ArtUpscaler::Progress& progress = {});
} // namespace uc
