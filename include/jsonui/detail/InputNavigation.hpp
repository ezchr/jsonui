#pragma once

#include <jsonui/frame.hpp>
#include <jsonui/input.hpp>

namespace jsonui::detail {

std::size_t parent_of(const frame& scene, std::size_t index) noexcept;
bool within(const frame& scene, std::size_t index, std::size_t ancestor) noexcept;
rect clipped_bounds(const control& node) noexcept;
bool pointer_candidate(const control& node, float x, float y) noexcept;
bool transparent_tooltip(const control& node) noexcept;
const control* pointer_hit(const frame& scene, float x, float y) noexcept;
std::size_t modal_boundary(const frame& scene) noexcept;
bool focusable(const control& node) noexcept;
bool focusable(const frame& scene, std::size_t index, std::size_t boundary) noexcept;
std::size_t find_path(const frame& scene, std::string_view path) noexcept;
std::size_t default_focus(const frame& scene, std::size_t boundary);
std::size_t next_focus(const frame& scene, std::size_t current, focus_direction direction,
                       const std::unordered_map<std::string, std::string>& remembered);

}
