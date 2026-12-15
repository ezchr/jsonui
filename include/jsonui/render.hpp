#pragma once

#include <jsonui/animation.hpp>
#include <jsonui/assets.hpp>
#include <jsonui/frame.hpp>
#include <jsonui/hud.hpp>
#include <jsonui/image.hpp>
#include <jsonui/text.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace jsonui {

struct render_options {
    // Physical pixels per GUI unit. The output is viewport × gui_scale pixels.
    float gui_scale = 1;
    // Straight RGBA cleared before drawing (0xAABBGGRR); 0 leaves a transparent background.
    std::uint32_t clear = 0;
    // Seconds; drives caret blinking and obfuscated glyphs.
    double time = 0;
    // Draw placeholder outlines for custom renderers that have no software implementation.
    bool custom_placeholders = false;
    // Game state for the native HUD/menu renderers (hearts, hunger, crosshair, splash text...).
    const hud_state* hud = nullptr;
    // Pixels for renderers showing game-rendered content (items, models, profile pictures).
    host_image_provider host_images;
    // Optional output for acknowledging visible sprite draws on the source frame.
    std::vector<presented_sprite>* presented_sprites = nullptr;
};

struct render_stats {
    std::size_t images = 0, glyphs = 0, labels = 0, customs = 0, missing_textures = 0;
};

// Optional hook for host-drawn custom renderers ("renderer" property). Return true when handled.
using custom_renderer = std::function<bool(const control&, image& target, float gui_scale)>;

// CPU reference rasterizer for a laid-out frame: sprites (UV, nine-slice, tiling, keep_ratio/fill,
// directional clip, tint, alpha, grayscale, point/bilinear sampling), Bedrock text (bitmap, MSDF and
// TrueType glyphs, shadows, formatting codes, alignment) and edit-box carets and selections.
class renderer {
  public:
    renderer(std::shared_ptr<const assets> resources, std::shared_ptr<const font_system> fonts);

    image render(const frame& scene, const render_options& options = {});
    void render_into(image& target, const frame& scene, const render_options& options = {});
    void set_custom_renderer(custom_renderer hook);

    const render_stats& stats() const noexcept {
        return stats_;
    }

    // Sounds custom renderers requested (e.g. hud.bubble.pop) since the last call.
    std::vector<sound_event> take_sounds();

  private:
    std::shared_ptr<const assets> resources_;
    std::shared_ptr<const font_system> fonts_;
    custom_renderer custom_;
    render_stats stats_;
    std::shared_ptr<void> custom_state_;
    std::vector<sound_event> sounds_;
};

}
