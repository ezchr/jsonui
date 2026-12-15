#include "jsonui/detail/InputNavigation.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <tuple>

namespace jsonui::detail {
namespace {

bool flag(const control& node, const char* name, bool fallback = false) {
    if (const auto* value = node.properties.Find(name)) {
        if (value->IsBool())
            return value->BoolOr();
        if (value->IsNumber())
            return value->NumberOr() != 0;
    }
    return fallback;
}

std::string text(const control& node, const std::string& key) {
    if (const auto* value = node.properties.Find(key))
        return value->StringOr("");
    return {};
}

double precedence(const control& node) {
    if (const auto* value = node.properties.Find("default_focus_precedence"); value && value->IsNumber())
        return std::isfinite(value->NumberOr()) ? value->NumberOr() : 0;
    return 0;
}

const char* axis_name(focus_direction direction) {
    switch (direction) {
    case focus_direction::left:
        return "left";
    case focus_direction::right:
        return "right";
    case focus_direction::up:
        return "up";
    case focus_direction::down:
        return "down";
    default:
        return "";
    }
}

std::string direction_link(const control& node, const std::string& direction) {
    if (auto direct = text(node, "focus_change_" + direction); !direct.empty())
        return direct;
    if (const auto* mapping = node.properties.Find("focus_mapping")) {
        if (mapping->IsObject()) {
            if (const auto* item = mapping->Find(direction); item && item->IsString())
                return item->StringOrEmpty();
            if (const auto* item = mapping->Find("focus_change_" + direction); item && item->IsString())
                return item->StringOrEmpty();
        } else if (mapping->IsArray()) {
            for (std::size_t i = 0; i < std::min<std::size_t>(1024, mapping->ArrayOrEmpty().size()); ++i) {
                const auto& row = mapping->ArrayOrEmpty()[i];
                const auto* dir = row.Find("direction");
                const auto* target = row.Find("focus_identifier");
                if (!target)
                    target = row.Find("target");
                if (dir && dir->StringOr("") == direction && target && target->IsString())
                    return target->StringOrEmpty();
            }
        }
    }
    return {};
}

std::size_t named_target(const frame& scene, std::size_t source, std::size_t boundary,
                         std::string_view name) {

    std::size_t scope = parent_of(scene, source);
    for (std::size_t depth = 0; depth < 128; ++depth) {
        if (boundary != no_control && !within(scene, scope, boundary))
            scope = boundary;
        for (std::size_t i = 0; i < scene.controls.size(); ++i) {
            const auto& node = scene.controls[i];
            if (focusable(scene, i, boundary) && within(scene, i, scope) &&
                (node.id == name || node.path == name || text(node, "focus_identifier") == name))
                return i;
        }
        if (scope == boundary || scope == no_control)
            break;
        scope = parent_of(scene, scope);
    }
    return no_control;
}

std::string navigation_mode(const control& node, const std::string& direction) {
    auto mode = text(node, "focus_navigation_mode_" + direction);
    if (mode.empty())
        mode = text(node, "focus_nagivation_mode_" + direction);
    if (mode.empty())
        mode = text(node, "focus_navigation_mode");
    return mode;
}

struct barrier {
    std::size_t scope = no_control;
    std::string mode;
};

barrier navigation_barrier(const frame& scene, std::size_t current, std::size_t modal,
                           const std::string& direction) {
    for (auto scope = parent_of(scene, current); scope != no_control; scope = parent_of(scene, scope)) {
        if (modal != no_control && !within(scene, scope, modal))
            break;
        const auto& node = scene.controls[scope];
        const auto mode = navigation_mode(node, direction);
        if (mode == "contained" || mode == "stop" || mode == "custom")
            return {scope, mode};
    }
    return {modal, {}};
}

std::size_t restore(const frame& scene, std::size_t current, std::size_t target, std::size_t boundary,
                    const std::unordered_map<std::string, std::string>& remembered) {
    if (target == no_control)
        return target;
    for (auto scope = parent_of(scene, target); scope != no_control; scope = parent_of(scene, scope)) {
        if (boundary != no_control && !within(scene, scope, boundary))
            break;
        if (within(scene, current, scope))
            break;
        const auto& node = scene.controls[scope];
        if (!flag(node, "use_last_focus"))
            continue;
        const auto it = remembered.find(node.path);
        if (it == remembered.end())
            continue;
        const auto last = find_path(scene, it->second);
        if (focusable(scene, last, boundary) && within(scene, last, scope))
            return last;
    }
    return target;
}

}

std::size_t parent_of(const frame& scene, std::size_t index) noexcept {
    if (index >= scene.controls.size())
        return no_control;
    const auto parent = scene.controls[index].parent_index;

    return parent < index ? parent : no_control;
}

bool within(const frame& scene, std::size_t index, std::size_t ancestor) noexcept {
    if (ancestor == no_control)
        return index < scene.controls.size();
    for (std::size_t depth = 0; index != no_control && depth < 128; ++depth) {
        if (index == ancestor)
            return true;
        index = parent_of(scene, index);
    }
    return false;
}

rect clipped_bounds(const control& node) noexcept {
    const auto& a = node.bounds;
    const auto& b = node.clip;
    const float x = std::max(a.x, b.x);
    const float y = std::max(a.y, b.y);
    return {x, y, std::max(0.f, std::min(a.x + a.width, b.x + b.width) - x),
            std::max(0.f, std::min(a.y + a.height, b.y + b.height) - y)};
}

std::size_t modal_boundary(const frame& scene) noexcept {
    std::size_t result = no_control;
    for (std::size_t i = 0; i < scene.controls.size(); ++i) {
        const auto& node = scene.controls[i];
        const auto clip = clipped_bounds(node);
        if (!node.enabled || clip.width <= 0 || clip.height <= 0 ||
            !(flag(node, "modal") || flag(node, "inline_modal")))
            continue;
        if (result == no_control || scene.controls[result].layer <= node.layer)
            result = i;
    }
    return result;
}

bool focusable(const control& node) noexcept {
    const auto clip = clipped_bounds(node);
    if (!node.enabled || clip.width <= 0 || clip.height <= 0 || !flag(node, "focus_enabled", true))
        return false;
    if (flag(node, "focus_enabled") || node.properties.Find("focus_identifier"))
        return true;
    return node.type == "button" || node.type == "toggle" || node.type == "slider" ||
           node.type == "edit_box" || node.type == "dropdown";
}

bool focusable(const frame& scene, std::size_t index, std::size_t boundary) noexcept {
    return index < scene.controls.size() && within(scene, index, boundary) &&
           focusable(scene.controls[index]);
}

std::size_t find_path(const frame& scene, std::string_view path) noexcept {
    if (!path.empty()) {
        for (std::size_t i = 0; i < scene.controls.size(); ++i) {
            if (scene.controls[i].path == path)
                return i;
        }
    }
    return no_control;
}

std::size_t default_focus(const frame& scene, std::size_t boundary) {
    std::size_t best = no_control;
    for (std::size_t i = 0; i < scene.controls.size(); ++i) {
        if (!focusable(scene, i, boundary))
            continue;
        if (best == no_control || precedence(scene.controls[i]) > precedence(scene.controls[best]))
            best = i;
    }
    return best;
}

std::size_t next_focus(const frame& scene, std::size_t current, focus_direction direction,
                       const std::unordered_map<std::string, std::string>& remembered) {
    const auto modal = modal_boundary(scene);
    if (!focusable(scene, current, modal))
        return default_focus(scene, modal);
    if (direction == focus_direction::next || direction == focus_direction::previous) {
        const auto count = scene.controls.size();
        for (std::size_t step = 1; step < count; ++step) {
            const auto i = direction == focus_direction::next ? (current + step) % count
                                                              : (current + count - step) % count;
            if (focusable(scene, i, modal))
                return i;
        }
        return current;
    }

    const auto dir = std::string(axis_name(direction));
    const auto limits = navigation_barrier(scene, current, modal, dir);
    const auto& source = scene.controls[current];
    std::string link;
    for (auto scope = current; scope != no_control; scope = parent_of(scene, scope)) {
        link = direction_link(scene.controls[scope], dir);
        if (!link.empty() || scope == limits.scope)
            break;
    }
    if (link == "FOCUS_OVERRIDE_STOP")
        return current;
    if (!link.empty()) {
        const auto target = named_target(scene, current, limits.scope, link);
        if (target != no_control)
            return restore(scene, current, target, limits.scope, remembered);
    }

    const auto a = clipped_bounds(source);
    const bool horizontal = direction == focus_direction::left || direction == focus_direction::right;
    const float sign = direction == focus_direction::left || direction == focus_direction::up ? -1.f : 1.f;
    const bool magnet = flag(source, "focus_magnet_enabled", true);
    const float x = a.x + a.width * .5f;
    const float y = a.y + a.height * .5f;
    std::size_t best = no_control;
    auto score = std::tuple{true, std::numeric_limits<double>::infinity()};
    for (std::size_t i = 0; i < scene.controls.size(); ++i) {
        if (i == current || !focusable(scene, i, limits.scope))
            continue;
        const auto b = clipped_bounds(scene.controls[i]);
        const double dx = double(b.x + b.width * .5f) - x;
        const double dy = double(b.y + b.height * .5f) - y;
        if ((horizontal ? dx : dy) * sign <= 0)
            continue;
        const bool overlap = horizontal ? a.y < b.y + b.height && b.y < a.y + a.height
                                        : a.x < b.x + b.width && b.x < a.x + a.width;
        const auto cost = std::tuple{magnet && !overlap, dx * dx + dy * dy};
        if (best == no_control || cost < score) {
            best = i;
            score = cost;
        }
    }
    if (best != no_control)
        return restore(scene, current, best, limits.scope, remembered);
    if (limits.mode == "stop")
        return current;
    if (limits.mode == "custom" && limits.scope != no_control) {
        const auto& container = scene.controls[limits.scope];
        auto custom = text(container, "focus_container_custom_" + dir);
        if (custom.empty())
            custom = text(container, "custom_" + dir);
        if (custom == "FOCUS_OVERRIDE_STOP")
            return current;
        if (!custom.empty()) {
            const auto target = named_target(scene, current, modal, custom);

            const auto outer = navigation_barrier(scene, limits.scope, modal, dir);
            if (target != no_control && within(scene, target, outer.scope))
                return restore(scene, current, target, outer.scope, remembered);
        }
    }
    bool wrap = false;
    for (auto scope = current; scope != no_control; scope = parent_of(scene, scope)) {
        const auto& node = scene.controls[scope];
        if (node.properties.Find("focus_wrap_enabled")) {
            wrap = flag(node, "focus_wrap_enabled");
            break;
        }
        if (scope == limits.scope)
            break;
    }
    if (!wrap)
        return current;

    auto edge = std::tuple{std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
    for (std::size_t i = 0; i < scene.controls.size(); ++i) {
        if (i == current || !focusable(scene, i, limits.scope))
            continue;
        const auto b = clipped_bounds(scene.controls[i]);
        const double cx = b.x + b.width * .5;
        const double cy = b.y + b.height * .5;
        const auto cost = std::tuple{(horizontal ? cx : cy) * sign, std::abs(horizontal ? cy - y : cx - x)};
        if (best == no_control || cost < edge) {
            best = i;
            edge = cost;
        }
    }
    return best == no_control ? current : restore(scene, current, best, limits.scope, remembered);
}

}
