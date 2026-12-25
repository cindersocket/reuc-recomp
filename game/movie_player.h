#pragma once
#include "gx_textures.h"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

namespace uc {
// The sharpened movies that tools/movie_sharpen prepared: AV1 files named <movie>-<size of its .sfd>.ivf in one folder. A thread decodes a few pictures ahead of
// the game, which asks for the picture with the number its own player shows; sound, timing and subtitles stay the game's.
class MoviePlayer {
public:
    explicit MoviePlayer(std::filesystem::path folder);
    ~MoviePlayer();
    // The game opened a movie: gets the pictures ready if there are any for this very file.
    void open(const std::string& movie, uint64_t size);
    // The picture to show in place of the game's own, in the game's colours: tone is its three tables of 256 for Y, Cb and Cr. Null: keep the game's (no such file, a damaged file, or the decoder is late).
    std::shared_ptr<const gx::TexturePixels> picture(uint32_t number, std::span<const uint8_t, 768> tone);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace uc
