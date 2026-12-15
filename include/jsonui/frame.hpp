#pragma once

#include <array>
#include <jsonui/args.hpp>
#include <jsonui/detail/FontKind.hpp>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace jsonui {
struct extent {
    float width = 0;
    float height = 0;
};

struct rect {
    float x = 0;
    float y = 0;
    float width = 0;
    float height = 0;

    bool contains(float px, float py) const noexcept;
};

inline constexpr std::size_t no_control = std::numeric_limits<std::size_t>::max();

struct scroll_wheel_regions {
    std::optional<rect> viewport;
    std::optional<rect> track;
};

struct control {
    std::string id, path, type, collection;
    int index = -1;
    int layer = 0;
    rect bounds, clip;
    float alpha = 1;
    bool enabled = true;
    std::string text;
    value properties;
    value property_bag;
    std::vector<std::string> lines;
    std::size_t parent_index = no_control;
    float scroll_offset = 0;
    float scroll_range = 0;

    float slider_start = 0, slider_end = 0;
    rect slider_thumb;
    bool slider_vertical = false;
    rect scroll_track;
    float scroll_max = 0;
    std::vector<value> binding_specs;
    std::size_t cycle_page = 0, cycle_pages = 0;
    int wheel_slice = -1;
    std::vector<std::string> wheel_states;
    std::string text_binding;
    bool scroll_content = false;
    bool scroll_horizontal = false;
    float scroll_viewport_length = 0;
    bool scroll_gesture = false; // The scroll view has the controls required to track a gesture.
    std::optional<bool> touch_scrollbar;
    std::optional<scroll_wheel_regions> scroll_wheel;
    bool scroll_gesture_motion = true; // Content movement is currently enabled.
    std::optional<float> slider_progress_ratio;
    // Once a binding enables inline slicing, an all-zero update still overrides metadata.
    std::optional<std::array<float, 4>> nine_slice_override;
    engine::FontKind font = engine::FontKind::Bitmap;
};

enum class command_kind { image, label, custom };

struct draw_command {
    command_kind kind;
    std::size_t control_index;
};

enum class presented_texture { ready, missing_placeholder };

struct presented_sprite {
    std::size_t control_index;
    presented_texture texture = presented_texture::ready;
};

struct frame {
    extent viewport;
    std::vector<control> controls;
    std::vector<draw_command> draws;
    std::size_t revision = 0;
    input_mode mode = input_mode::keyboard_mouse;
    const control* hit_test(float x, float y) const noexcept;
};
}
