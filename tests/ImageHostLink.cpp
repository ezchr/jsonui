// Mimics a host that already owns public STB symbols, like Perlin.
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <jsonui/image.hpp>
#include "../src/render/ImageInternal.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <vector>

namespace {
void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

// Two 1x2 GIF frames (red, blue), 70 ms and 120 ms. Generated for this test.
constexpr std::array<std::uint8_t, 109> gif_bytes{
    0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x01, 0x00, 0x02, 0x00, 0x81, 0x00, 0x00, 0xff, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x21, 0xff, 0x0b, 0x4e, 0x45, 0x54, 0x53,
    0x43, 0x41, 0x50, 0x45, 0x32, 0x2e, 0x30, 0x03, 0x01, 0x00, 0x00, 0x00, 0x21, 0xf9, 0x04, 0x00,
    0x07, 0x00, 0x00, 0x00, 0x2c, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x00, 0x08, 0x05,
    0x00, 0x01, 0x00, 0x08, 0x08, 0x00, 0x21, 0xf9, 0x04, 0x01, 0x0c, 0x00, 0x01, 0x00, 0x2c, 0x00,
    0x00, 0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x81, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x08, 0x05, 0x00, 0x01, 0x00, 0x08, 0x08, 0x00, 0x3b};
}

int main() {
    // Force both archives to provide their own read/write implementations.
    const jsonui::image source{1, 2, {255, 0, 0, 255, 0, 0, 255, 255}};
    const auto png = jsonui::encode_png(source);
    require(!png.empty(), "jsonui PNG encoding failed");
    int w = 0, h = 0, channels = 0;
    using Pixels = std::unique_ptr<stbi_uc, decltype(&stbi_image_free)>;
    const Pixels host(stbi_load_from_memory(png.data(), static_cast<int>(png.size()), &w, &h,
                                           &channels, 4), stbi_image_free);
    require(host && w == 1 && h == 2 && std::equal(source.rgba.begin(), source.rgba.end(), host.get()),
            "host could not decode jsonui PNG");
    std::vector<std::uint8_t> host_png;
    require(stbi_write_png_to_func([](void* context, void* data, int size) {
                auto& out = *static_cast<std::vector<std::uint8_t>*>(context);
                const auto* bytes = static_cast<const std::uint8_t*>(data);
                out.insert(out.end(), bytes, bytes + size);
            }, &host_png, 1, 2, 4, source.rgba.data(), 4) != 0,
            "host PNG encoding failed");
    const auto cross = jsonui::decode_image(host_png);
    require(cross && cross->rgba == source.rgba, "jsonui could not decode host PNG");
    // Host global settings must not leak into jsonui's own codec.
    stbi_set_flip_vertically_on_load(1);
    stbi_flip_vertically_on_write(1);
    const Pixels flipped(stbi_load_from_memory(png.data(), static_cast<int>(png.size()), &w, &h,
                                              &channels, 4), stbi_image_free);
    require(flipped && flipped.get()[2] == 255, "host flip setting did not take effect");
    const auto independent_read = jsonui::decode_image(png);
    require(independent_read && independent_read->rgba == source.rgba, "host read settings leaked into jsonui");
    require(jsonui::encode_png(source) == png, "host write settings leaked into jsonui");
    // GIF rendering previously called the external STB symbol from a second TU.
    const auto gif = jsonui::raster::decode_gif(gif_bytes);
    require(gif && gif->frames.size() == 2 && gif->total_ms == 190, "animated GIF decode failed");
    require(gif->delays_ms == std::vector<int>{70, 120}, "GIF frame timing changed");
    require(gif->frames[0].pixel(0, 0)[0] == 255 && gif->frames[1].pixel(0, 0)[2] == 255,
            "GIF colors changed");
    require(!jsonui::raster::decode_gif({}), "empty GIF was accepted");
    std::cout << "Host STB coexistence, PNG round trip, settings isolation, GIF playback data passed\n";
}
