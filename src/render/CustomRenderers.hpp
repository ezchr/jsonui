#pragma once
// The game's native custom renderers ("renderer": "...") drawn in software.

#include "Canvas.hpp"
#include "ImageInternal.hpp"

#include <jsonui/animation.hpp>
#include <jsonui/assets.hpp>
#include <jsonui/hud.hpp>
#include <jsonui/text.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace jsonui::raster {

// Per-control state for renderers that animate or remember values between frames.
struct custom_state {
    std::uint64_t updates = 0;
    bool pop_ready = true;
    std::mt19937 rng{4919};
    std::array<int, 10> shake{};
    std::optional<std::array<int, 7>> last_hearts;
    std::uint64_t last_tick = 0;
    std::optional<std::string> splash;
    std::string qr_content;
    std::optional<image> qr;
    std::string gif_path;
    std::shared_ptr<gif_frames> gif;
    double started = -1;
    float indicator_fade = 0;
};

struct custom_context {
    canvas& cv;
    irect clip;
    const control& node;
    const frame& scene;
    const hud_state* hud;
    const assets* resources;
    const font_system* fonts;
    const host_image_provider* host;
    double time;
    custom_state& state;
    std::vector<sound_event>& sounds;
};

// Returns false when the renderer name is unknown or needs host content that is not available.
bool draw_custom(std::string_view renderer, custom_context& context);

}
