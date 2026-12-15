#pragma once

#include <jsonui/image.hpp>

#include <memory>

namespace jsonui::raster {

struct gif_frames {
    std::vector<image> frames;
    std::vector<int> delays_ms;
    int total_ms = 0;
};

// Internal animated-image decoder, implemented beside the private STB instance.
std::shared_ptr<gif_frames> decode_gif(std::span<const std::uint8_t> bytes);

}
