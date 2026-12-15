#include "jsonui/detail/InputNavigation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>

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

std::int32_t precedence(const control& node) {
    if (const auto* value = node.properties.Find("default_focus_precedence")) {
        if (const auto priority = value->GetIf<std::int64_t>(); priority &&
                                                    *priority >= std::numeric_limits<std::int32_t>::min() &&
                                                    *priority <= std::numeric_limits<std::int32_t>::max())
            return static_cast<std::int32_t>(*priority);
    }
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

std::size_t named_target(const frame& scene, std::size_t boundary, std::string_view name) {
    for (std::size_t i = 0; i < scene.controls.size(); ++i) {
        const auto* identifier = scene.controls[i].properties.Find("focus_identifier");
        if (identifier && identifier->IsString() && identifier->StringOrEmpty() == name &&
            focusable(scene, i, boundary))
            return i;
    }
    return no_control;
}

bool is_focus_container(const control& node) {
    const auto* setting = node.properties.Find("focus_container");
    return setting && setting->BoolOr(setting->IsInteger() && setting->IntegerOr(1) != 0);
}

bool wraps_focus(const control& node) {
    const auto* setting = node.properties.Find("focus_wrap_enabled");
    return !setting || setting->BoolOr(!setting->IsInteger() || setting->IntegerOr(1) != 0);
}

bool accepts_focus(const control& node) {
    const auto* enabled = node.properties.Find("focus_enabled");
    return node.enabled && node.bounds.width > 0 && node.bounds.height > 0 && enabled &&
           enabled->BoolOr(enabled->IsInteger() && enabled->IntegerOr(1) != 0);
}

std::size_t focus_container_of(const frame& scene, std::size_t index, std::size_t modal) {
    for (auto scope = index; scope != no_control && within(scene, scope, modal);
         scope = parent_of(scene, scope)) {
        if (is_focus_container(scene.controls[scope]))
            return scope;
    }
    return no_control;
}

std::size_t remembered_focus(const frame& scene, std::size_t scope,
                             const std::unordered_map<std::string, std::string>& remembered) {
    const auto& container = scene.controls[scope];
    if (!flag(container, "use_last_focus"))
        return no_control;
    const auto saved = remembered.find(container.path);
    if (saved == remembered.end())
        return no_control;
    const auto last = find_path(scene, saved->second);
    return focusable(scene, last, scope) ? last : no_control;
}

std::size_t custom_focus_target(const frame& scene, std::size_t source, std::size_t modal,
                                const value& routes,
                                const std::unordered_map<std::string, std::string>& remembered) {
    if (!routes.IsArray())
        return no_control;

    const auto& from = scene.controls[source].bounds;
    for (const auto& entry : routes.ArrayOrEmpty()) {
        const auto* container = entry.Find("other_focus_container_name");
        const auto* inside = entry.Find("focus_id_inside");
        const auto container_name = container ? container->StringOr("") : std::string{};
        const auto target_name = inside ? inside->StringOr("") : std::string{};
        if (container_name.empty() && target_name.empty())
            continue;

        std::size_t first_container = no_control;
        std::size_t nearest = no_control;
        float distance = std::numeric_limits<float>::max();
        for (std::size_t i = 0; i < scene.controls.size(); ++i) {
            if (!focusable(scene, i, modal))
                continue;
            const auto scope = container_name.empty() ? no_control : focus_container_of(scene, i, modal);
            if (!container_name.empty() &&
                (scope == no_control || scene.controls[scope].id != container_name))
                continue;
            const auto& node = scene.controls[i];
            if (!target_name.empty()) {
                if (node.id == target_name)
                    return i;
                continue;
            }
            if (first_container == no_control)
                first_container = scope;
            const auto& to = node.bounds;
            const float dx = (to.x + to.width * .5f) - (from.x + from.width * .5f);
            const float dy = (to.y + to.height * .5f) - (from.y + from.height * .5f);
            const float squared = dx * dx + dy * dy;
            if (squared < distance) {
                nearest = i;
                distance = squared;
            }
        }
        if (first_container != no_control && !within(scene, source, first_container)) {
            const auto last = remembered_focus(scene, first_container, remembered);
            if (last != no_control)
                return last;
        }
        if (nearest != no_control)
            return nearest;
    }
    return no_control;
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

bool pointer_target(const control& node) noexcept {
    const auto& type = node.type;
    return type == "button" || type == "toggle" || type == "slider" || type == "edit_box" ||
           type == "input_panel" || type == "scroll_view" || type == "dropdown" || type == "slider_box" ||
           type == "tooltip_trigger" || type == "selection_wheel" || node.scroll_track.height > 0;
}

bool transparent_tooltip(const control& node) noexcept {
    return node.type == "tooltip_trigger" && !flag(node, "consume_hover_events", true);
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
    return clip.width > 0 && clip.height > 0 && accepts_focus(node);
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
    std::int32_t best_priority = 0;
    float best_position = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < scene.controls.size(); ++i) {
        const auto& node = scene.controls[i];
        if (!focusable(scene, i, boundary))
            continue;
        const auto priority = precedence(node);
        const auto position = node.bounds.x + node.bounds.y * scene.viewport.width;
        if (priority > best_priority || (priority == best_priority && position < best_position)) {
            best = i;
            best_priority = priority;
            best_position = position;
        }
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
    const auto& source = scene.controls[current];
    const auto link = direction_link(source, dir);
    if (link == "FOCUS_OVERRIDE_STOP")
        return current;
    if (!link.empty()) {
        const auto target = named_target(scene, modal, link);
        if (target != no_control)
            return target;
    }

    const auto& a = source.bounds;
    const bool horizontal = direction == focus_direction::left || direction == focus_direction::right;
    const float sign = direction == focus_direction::left || direction == focus_direction::up ? -1.f : 1.f;
    const float half_width = a.width * .5f;
    const float half_height = a.height * .5f;
    // Bedrock starts the directional search two UI units inside the source edge.
    const float x = a.x + half_width + (horizontal ? sign * (half_width - 2.f) : 0.f);
    const float y = a.y + half_height + (horizontal ? 0.f : sign * (half_height - 2.f));
    const float minimum_alignment =
        std::min(.02f, (horizontal ? half_width : half_height) / std::hypot(half_width, half_height));
    const auto search = [&](float origin_x, float origin_y, std::size_t scope, bool clipped) {
        std::size_t best = no_control;
        float best_distance = std::numeric_limits<float>::infinity();
        for (std::size_t i = 0; i < scene.controls.size(); ++i) {
            if (i == current || !within(scene, i, scope))
                continue;
            const auto& node = scene.controls[i];
            if (!(clipped ? focusable(node) : accepts_focus(node)))
                continue;
            const auto& b = node.bounds;
            const float target_x =
                horizontal ? (sign > 0 ? b.x : b.x + b.width) : std::clamp(origin_x, b.x, b.x + b.width);
            const float target_y =
                horizontal ? std::clamp(origin_y, b.y, b.y + b.height) : (sign > 0 ? b.y : b.y + b.height);
            const float dx = target_x - origin_x;
            const float dy = target_y - origin_y;
            const float distance = std::sqrt(dx * dx + dy * dy);
            const float alignment = distance > std::numeric_limits<float>::epsilon()
                                        ? sign * (horizontal ? dx : dy) / distance
                                        : 1.f;
            if (alignment >= minimum_alignment && distance < best_distance) {
                best = i;
                best_distance = distance;
            }
        }
        return best;
    };
    auto best = no_control;
    for (auto scope = current; scope != no_control && within(scene, scope, modal);
         scope = parent_of(scene, scope)) {
        if (scene.controls[scope].scroll_content) {
            best = search(x, y, scope, false);
            if (best != no_control)
                break;
        }
    }
    if (best == no_control)
        best = search(x, y, modal, true);
    if (best == no_control && wraps_focus(source)) {
        const float wrap_x = sign > 0 ? 0.f : scene.viewport.width;
        const float wrap_y = sign > 0 ? 0.f : scene.viewport.height;
        best = search(horizontal ? wrap_x : x, horizontal ? y : wrap_y, modal, true);
    }
    if (best == no_control)
        return current;

    const auto from_scope = focus_container_of(scene, current, modal);
    const auto to_scope = focus_container_of(scene, best, modal);
    if (from_scope == no_control)
        return best;

    const auto& container = scene.controls[from_scope];
    if (from_scope == to_scope) {
        const auto& b = scene.controls[best].bounds;
        const float delta = horizontal ? b.x - a.x : b.y - a.y;
        return !wraps_focus(container) && delta * sign < 0.f ? current : best;
    }

    const auto mode = text(container, "focus_navigation_mode_" + dir);
    if (mode == "stop" ||
        (mode == "contained" && to_scope != no_control && !within(scene, to_scope, from_scope)))
        return current;
    if (mode == "custom") {
        if (const auto* routes = container.properties.Find("focus_container_custom_" + dir)) {
            const auto target = custom_focus_target(scene, current, modal, *routes, remembered);
            if (target != no_control)
                return target;
        }
    }
    if (to_scope != no_control && !within(scene, from_scope, to_scope)) {
        const auto last = remembered_focus(scene, to_scope, remembered);
        if (last != no_control)
            return last;
    }
    return best;
}

}
