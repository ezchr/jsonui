#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace jsonui {

// Straight (non-premultiplied) RGBA8 pixels, rows top to bottom.
struct image {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;

    bool empty() const noexcept {
        return width <= 0 || height <= 0 || rgba.size() != std::size_t(width) * std::size_t(height) * 4;
    }

    const std::uint8_t* pixel(int x, int y) const noexcept {
        return rgba.data() + (std::size_t(y) * std::size_t(width) + std::size_t(x)) * 4;
    }
};

// Decodes PNG, TGA, JPEG and BMP. Images larger than 16384 pixels on a side are rejected.
std::optional<image> decode_image(std::span<const std::uint8_t> bytes);
std::optional<image> load_image(const std::filesystem::path& path);
std::vector<std::uint8_t> encode_png(const image& source);
bool save_png(const std::filesystem::path& path, const image& source);

}
