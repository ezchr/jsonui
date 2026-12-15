#pragma once

#include <jsonui/frame.hpp>

#include <algorithm>
#include <cmath>

namespace jsonui::detail {

inline bool wheel_supports_iteration(input_mode mode) {
    return mode == input_mode::keyboard_mouse || mode == input_mode::gamepad_and_mouse;
}

inline int wheel_slice_count(const value& properties) {
    const auto* count = properties.Find("slice_count");
    return static_cast<int>(std::clamp<std::int64_t>(count ? (count->IsInteger() ? count->IntegerOr(1) : 1) : 1, 0, 16384));
}

inline int wheel_initial_slice(const value& properties, int count) {
    const auto* initial = properties.Find("initial_button_slice");
    const auto index = initial ? (initial->IsInteger() ? initial->IntegerOr(-1) : -1) : -1;
    return index >= 0 && index < count ? static_cast<int>(index) : -1;
}

inline int wheel_step(int selection, int count, bool clockwise) {
    if (count == 0)
        return -1;
    if (selection < 0)
        return 0;
    return clockwise ? (selection + 1) % count : (selection + count - 1) % count;
}

inline int wheel_angle_slice(float x, float y, int count) {
    const float step = 360.f / static_cast<float>(count);
    constexpr float degrees = 57.29578f;
    const float angle = 180.f - step * .5f + std::atan2(y, x) * degrees;
    return std::clamp(static_cast<int>((angle < 0.f ? angle + 360.f : angle) / step), 0, count - 1);
}

inline int wheel_pointer_slice(const control& node, float x, float y) {
    const auto count = wheel_slice_count(node.properties);
    if (count == 0 || !std::isfinite(x) || !std::isfinite(y))
        return -1;
    const float halfWidth = node.bounds.width * .5f, halfHeight = node.bounds.height * .5f;
    const float dx = x - (node.bounds.x + halfWidth), dy = y - (node.bounds.y + halfHeight);
    const auto radius = [&](const char* key, double fallback) {
        const auto* entry = node.properties.Find(key);
        const double ratio = entry ? entry->NumberOr(fallback) : fallback;
        return std::min(halfWidth, halfHeight) * static_cast<float>(ratio);
    };
    const float distance = dx * dx + dy * dy;
    const float inner = radius("inner_radius", 0), outer = radius("outer_radius", 1);
    return distance > inner * inner && distance <= outer * outer ? wheel_angle_slice(dx, dy, count) : -1;
}

}
