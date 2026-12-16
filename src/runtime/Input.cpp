#include "jsonui/detail/InputNavigation.hpp"
#include "jsonui/detail/Slider.hpp"
#include "jsonui/detail/SelectionWheel.hpp"
#include <jsonui/jsonui.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace jsonui {
namespace {

const control* lookup(const frame& scene, std::string_view path) {
    const auto index = detail::find_path(scene, path);
    if (!detail::within(scene, index, detail::modal_boundary(scene)))
        return nullptr;
    const auto& node = scene.controls[index];
    return node.enabled && node.bounds.width > 0 && node.bounds.height > 0 ? &node : nullptr;
}

std::string property(const control& node, const char* name) {
    if (const auto* entry = node.properties.Find(name))
        return entry->StringOr("");
    return {};
}

bool mapping_flag(const value& mapping, std::string_view key, bool fallback) {
    const auto* entry = mapping.Find(key);
    if (!entry)
        return fallback;
    if (entry->IsBool())
        return entry->BoolOr();
    if (entry->IsNumber())
        return entry->NumberOr() != 0;
    return fallback;
}

// A button_mappings entry, normalised. mapping_type is pressed (default), focused or global; scope
// is view (default: the control itself) or controller (the control or anything inside it).
struct mapping_view {
    std::string_view from, to, type, scope;
    bool select, deselect, consume;
};

std::optional<mapping_view> read_mapping(const value& mapping) {
    const auto* from = mapping.Find("from_button_id");
    const auto* to = mapping.Find("to_button_id");
    if (!from || !to || !from->IsString() || !to->IsString() || mapping_flag(mapping, "ignored", false))
        return std::nullopt;
    const auto text = [&](std::string_view key, std::string_view fallback) -> std::string_view {
        const auto* entry = mapping.Find(key);
        return entry && entry->IsString() ? std::string_view(entry->StringOrEmpty()) : fallback;
    };
    return mapping_view{from->StringOrEmpty(),
                        to->StringOrEmpty(),
                        text("mapping_type", "pressed"),
                        text("scope", "view"),
                        mapping_flag(mapping, "handle_select", true),
                        mapping_flag(mapping, "handle_deselect", true),
                        mapping_flag(mapping, "consume_event", true)};
}

bool mode_matches(const value& entry, input_mode mode) {
    const auto* filter = entry.Find("input_mode_condition");
    if (!filter)
        return true;
    const auto condition = filter->StringOrEmpty();
    const bool gamepad = mode == input_mode::gamepad || mode == input_mode::gamepad_and_mouse;
    return (condition != "gamepad" || gamepad) && (condition != "not_gamepad" || !gamepad);
}

std::span<const value> mappings_of(const control& c) {
    const auto* mappings = c.properties.Find("button_mappings");
    if (!mappings || !mappings->IsArray())
        return {};
    return mappings->ArrayOrEmpty();
}

bool edit_interaction(const control& c, std::string_view source, input_mode mode, bool selecting) {
    for (const auto& entry : mappings_of(c)) {
        const auto mapping = read_mapping(entry);
        if (mapping && mapping->from == source && mode_matches(entry, mode))
            return selecting ? mapping->select : mapping->deselect;
    }
    return true;
}

bool edit_allows_newline(const control& c) {
    return mapping_flag(c.properties, "enabled_newline", mapping_flag(c.properties, "multiline", false));
}

input_event event(const control& c, input_phase phase, int pointer = 0, float x = 0, float y = 0) {
    input_event result{phase, c.path, property(c, "button_id"), c.collection, c.index, pointer, x, y};
    if (phase != input_phase::press && phase != input_phase::activate)
        return result;
    for (const auto& entry : mappings_of(c)) {
        const auto mapping = read_mapping(entry);
        if (!mapping || (mapping->from != "button.menu_select" && mapping->from != "button.menu_ok"))
            continue;
        if (mapping->type == "global")
            continue; // global mappings are routed through input_router::button
        if (phase == input_phase::press ? !mapping->select : !mapping->deselect)
            continue;
        result.action = std::string(mapping->to);
        if (mapping->consume)
            break;
    }
    return result;
}

input_event change(const control& c, std::string_view key, value data, int pointer = 0, float x = 0,
                   float y = 0) {
    auto result = event(c, input_phase::change, pointer, x, y);
    result.property = key;
    result.data = std::move(data);
    return result;
}

input_event wheel_event(const control& wheel, input_phase phase, int slice, const char* action,
                        int pointer = 0, float x = 0, float y = 0) {
    auto result = event(wheel, phase, pointer, x, y);
    result.action = property(wheel, action);
    result.property = "#hover_slice";
    result.data = value(slice);
    return result;
}

const control* owner(const frame& scene, const control* node, std::string_view type) {
    // Controls already carry their parent index. Walk the ancestry without
    // searching every control path again on every pointer move.
    for (std::size_t depth = 0; node && depth < 128; ++depth) {
        if (node->type == type)
            return node;
        const auto index = node->parent_index;
        node = index < scene.controls.size() ? &scene.controls[index] : nullptr;
    }
    return nullptr;
}

const control* target(const frame& scene, const control* hit, float x, float y) {

    if (const auto* slider = owner(scene, hit, "slider");
        slider && (hit == slider || hit->type == "slider_box" || slider->slider_thumb.contains(x, y)))
        return slider;

    if (const auto* view = owner(scene, hit, "scroll_view")) {
        if (view->scroll_thumb_index < scene.controls.size()) {
            const auto& thumb = scene.controls[view->scroll_thumb_index];
            if (thumb.enabled && thumb.scroll_max > 0 && thumb.clip.contains(x, y) &&
                thumb.scroll_track.contains(x, y))
                return &thumb;
        } else if (view->scroll_range > 0 && (hit == view || hit->type == "scroll_track")) {
            // Manually assembled frames can omit the reverse link.
            for (const auto& node : scene.controls)
                if (node.enabled && node.scroll_max > 0 && node.scroll_track.contains(x, y) &&
                    node.clip.contains(x, y) && owner(scene, &node, "scroll_view") == view)
                    return &node;
        }
    }
    return hit;
}

const control* target(const frame& scene, float x, float y) {
    return target(scene, scene.hit_test(x, y), x, y);
}

void append(std::vector<input_event>& to, std::vector<input_event> from) {
    to.insert(to.end(), std::make_move_iterator(from.begin()), std::make_move_iterator(from.end()));
}

}

std::vector<input_event> input_router::focus(const frame& scene, const control* target) {
    std::vector<input_event> events;
    const std::string next = target ? target->path : std::string{};
    if (next == focus_)
        return events;
    if (!focus_.empty())
        events.push_back({input_phase::blur, focus_});
    focus_ = next;
    if (target) {
        for (auto i = detail::parent_of(scene, detail::find_path(scene, next)); i != no_control;
             i = detail::parent_of(scene, i)) {
            if (remembered_.size() < 16384 || remembered_.contains(scene.controls[i].path))
                remembered_[scene.controls[i].path] = next;
        }
        events.push_back(event(*target, input_phase::focus));
    }
    return events;
}

std::vector<input_event> input_router::drag(const frame& scene, capture& held, float x, float y) {
    const auto* c = lookup(scene, held.event.path);
    if (!c || !std::isfinite(x) || !std::isfinite(y))
        return {};
    if (held.kind == capture_kind::slider && c->type == "slider") {
        const auto steps = detail::slider_steps(c->properties, c->property_bag);
        const bool vertical = c->slider_vertical;
        const auto length = c->slider_end - c->slider_start;
        if (length <= 0)
            return {};
        const auto position = (vertical ? y : x) - held.offset;
        const auto number = detail::slider_from_fraction((position - c->slider_start) / length, steps);
        if (std::abs(number - held.last_value) <= 1.e-7)
            return {};
        held.last_value = number;
        auto e = change(*c, "#slider_value", value(number), held.event.pointer, x, y);
        e.action = property(*c, "slider_track_button");
        return {std::move(e)};
    }
    if (held.kind == capture_kind::button && held.event.place_caret && editing_ == c->path) {
        if (x == held.start_x && y == held.start_y)
            return {};
        held.start_x = x;
        held.start_y = y;
        auto selection = event(*c, input_phase::change, held.event.pointer, x, y);
        selection.place_caret = selection.extend = true;
        return {std::move(selection)};
    }
    if (held.kind == capture_kind::button) {
        // A press that travels inside a touch-mode scroll view becomes a content drag (gesture scrolling).
        if (scene.mode == input_mode::touch || std::hypot(x - held.start_x, y - held.start_y) < 4)
            return {};
        const control* view = owner(scene, c, "scroll_view");
        const auto* touch = view ? view->properties.Find("touch_mode") : nullptr;
        if (!view || !touch || !touch->BoolOr(false) || view->scroll_range <= 0)
            return {};
        auto cancelled = held.event;
        cancelled.phase = input_phase::cancel;
        held.event = event(*view, input_phase::press, held.event.pointer, held.start_x, held.start_y);
        held.kind = capture_kind::pan;
        held.last_value = view->scroll_offset;
        std::vector<input_event> out{std::move(cancelled)};
        append(out, drag(scene, held, x, y));
        return out;
    }
    if (held.kind == capture_kind::pan && c->type == "scroll_view") {
        const auto displacement = c->scroll_horizontal ? x - held.start_x : y - held.start_y;
        const float offset =
            std::clamp(static_cast<float>(held.last_value) - displacement, 0.f, c->scroll_range);
        if (std::abs(offset - c->scroll_offset) <= 1.e-5f)
            return {};
        return {change(*c, "#scroll_offset", value(double(offset)), held.event.pointer, x, y)};
    }
    if (held.kind == capture_kind::scrollbar) {
        const auto* scroll = owner(scene, c, "scroll_view");
        const bool horizontal = c->scroll_horizontal;
        const float trackLength = horizontal ? c->scroll_track.width : c->scroll_track.height;
        const float travel = trackLength - (horizontal ? c->bounds.width : c->bounds.height);
        if (held.track_press || !scroll || travel <= 0 || c->scroll_max <= 0)
            return {};
        const float delta = horizontal ? x - held.start_x : y - held.start_y;
        const double offset =
            std::clamp(held.scroll_origin + delta * (c->scroll_max / travel), 0.0, double(c->scroll_max));
        if (std::abs(offset - held.last_value) <= 1.e-5)
            return {};
        held.last_value = offset;
        return {change(*scroll, "#scroll_offset", value(offset), held.event.pointer, x, y)};
    }
    return {};
}

std::vector<input_event> input_router::press(const frame& scene, int pointer, float x, float y) {
    auto events = cancel(pointer);
    const auto* hit = target(scene, x, y);
    if (scene.mode != input_mode::touch && !editing_.empty() && (!hit || hit->path != editing_))
        append(events, select_edit(scene, false));
    if (const auto* c = hit) {
        if (detail::focusable(*c))
            append(events, focus(scene, c));
        capture held;
        held.event = event(*c, input_phase::press, pointer, x, y);
        if (scene.mode != input_mode::touch && c->type == "edit_box" &&
            edit_interaction(*c, "button.menu_select", scene.mode, true)) {
            if (editing_ != c->path && editing_.empty()) {
                editing_ = c->path;
                events.push_back(event(*c, input_phase::select, pointer, x, y));
            }
            held.event.place_caret = editing_ == c->path;
        }
        held.kind = c->type == "slider"          ? capture_kind::slider
                    : c->scroll_track.height > 0 ? capture_kind::scrollbar
                    : scene.mode != input_mode::touch && c->type == "scroll_view" && c->properties.Find("touch_mode") &&
                            c->properties.Find("touch_mode")->BoolOr(false)
                        ? capture_kind::pan
                        : capture_kind::button;
        held.start_x = x;
        held.start_y = y;
        if (held.kind == capture_kind::pan)
            held.last_value = c->scroll_offset;
        if (held.kind == capture_kind::slider) {
            held.last_value = detail::slider_value(c->property_bag);
            if (c->slider_thumb.contains(x, y)) {
                const auto& thumb = c->slider_thumb;
                held.offset = c->slider_vertical ? y - (thumb.y + thumb.height * .5f)
                                                 : x - (thumb.x + thumb.width * .5f);
            }
        } else if (held.kind == capture_kind::scrollbar) {
            const bool horizontal = c->scroll_horizontal;
            held.offset = horizontal ? x : y;
            if (const auto* scroll = owner(scene, c, "scroll_view")) {
                held.scroll_origin = held.last_value = scroll->scroll_offset;
                if (!c->bounds.contains(x, y)) {
                    held.track_press = true;
                    const auto& track = c->scroll_track;
                    const float distance = held.offset - (horizontal ? track.x : track.y);
                    const float length = horizontal ? track.width : track.height;
                    const float mid = horizontal ? c->bounds.x + .5f * c->bounds.width
                                                 : c->bounds.y + .5f * c->bounds.height;
                    const float step =
                        held.offset < mid ? -c->scroll_viewport_length : c->scroll_viewport_length;
                    const float offset =
                        std::clamp(page_scroll_tracks ? scroll->scroll_offset + step
                                                      : distance / std::max(.001f, length) * c->scroll_max,
                                   0.f, c->scroll_max);
                    if (offset != held.last_value) {
                        held.last_value = offset;
                        events.push_back(change(*scroll, "#scroll_offset", value(double(offset)), pointer, x, y));
                    }
                }
            }
        }
        events.push_back(held.event);
        auto& stored = captures_.insert_or_assign(pointer, std::move(held)).first->second;
        append(events, drag(scene, stored, x, y));
    }
    if (scene.mode == input_mode::touch && std::isfinite(x) && std::isfinite(y)) {
        auto [it, inserted] = captures_.try_emplace(pointer);
        if (inserted)
            it->second.event = {input_phase::press, {}, {}, {}, -1, pointer};
        begin_gestures(scene, it->second, hit, pointer, x, y, events);
        if (inserted && it->second.gestures.empty())
            captures_.erase(it);
    }
    return events;
}

void input_router::begin_gestures(const frame& scene, capture& held, const control* hit, int pointer, float x,
                                  float y, std::vector<input_event>& out) {
    held.gesture_x = x;
    held.gesture_y = y;
    const auto modal = detail::modal_boundary(scene);
    const auto* thumbOwner = held.kind == capture_kind::scrollbar ? owner(scene, hit, "scroll_view") : nullptr;
    const auto independent = [](const control& scroll) {
        return mapping_flag(scroll.properties, "always_listen_to_input", false) &&
               mapping_flag(scroll.properties, "always_handle_pointer", false);
    };
    const auto qualifies = [&](std::size_t index) {
        const auto& scroll = scene.controls[index];
        if (!scroll.enabled || (!scroll.scroll_gesture && !scroll.touch_scrollbar) ||
            !detail::within(scene, index, modal) || !detail::clipped_bounds(scroll).contains(x, y))
            return false;
        const auto action = property(scroll, "scrollbar_touch_button");
        return !action.empty() && std::ranges::any_of(mappings_of(scroll), [&](const auto& entry) {
            const auto mapped = read_mapping(entry);
            return mapped && mapped->from == "button.menu_select" && mapped->to == action &&
                   mode_matches(entry, scene.mode);
        });
    };
    const auto begin = [&](const control& scroll) {
        for (const auto& [id, capture] : captures_)
            if (std::ranges::find(capture.gestures, scroll.path, &scroll_capture::path) != capture.gestures.end())
                return;
        held.gestures.push_back({scroll.path, &scroll == thumbOwner});
        out.push_back(event(scroll, input_phase::scroll_gesture_begin, pointer, x, y));
    };
    if (hit && held.kind != capture_kind::slider) {
        for (auto index = detail::find_path(scene, hit->path); index != no_control;
             index = detail::parent_of(scene, index)) {
            if (!qualifies(index))
                continue;
            const auto& scroll = scene.controls[index];
            if (!independent(scroll))
                begin(scroll);
            break;
        }
    }
    for (std::size_t i = 0; i < scene.controls.size(); ++i)
        if (independent(scene.controls[i]) && qualifies(i))
            begin(scene.controls[i]);
}

void input_router::move_gestures(const frame& scene, capture& held, float x, float y,
                                 std::vector<input_event>& out) {
    if (!std::isfinite(x) || !std::isfinite(y))
        return;
    const float dx = std::exchange(held.gesture_x, x) - x;
    const float dy = std::exchange(held.gesture_y, y) - y;
    for (auto& gesture : held.gestures) {
        const auto* scroll = lookup(scene, gesture.path);
        if (!scroll || gesture.direct_thumb || !scroll->scroll_gesture_motion ||
            !mapping_flag(scroll->properties, "hover_enabled", true))
            continue;
        const float delta = scroll->scroll_horizontal ? dx : dy;
        if (delta == 0.f || !std::isfinite(delta))
            continue;
        gesture.distance += std::abs(delta);
        held.swiped |= gesture.distance > 5.f;
        auto movement = event(*scroll, input_phase::scroll_gesture_move, held.event.pointer, x, y);
        movement.wheel = delta;
        out.push_back(std::move(movement));
    }
}

void input_router::end_gestures(const capture& held, input_phase phase, std::vector<input_event>& out) {
    for (const auto& gesture : held.gestures)
        out.push_back({phase, gesture.path, {}, {}, -1, held.event.pointer});
}

std::vector<input_event> input_router::move(const frame& scene, int pointer, float x, float y) {
    std::vector<input_event> events;
    if (scene.mode == input_mode::touch) {
        if (auto it = captures_.find(pointer); it != captures_.end()) {
            move_gestures(scene, it->second, x, y, events);
            append(events, drag(scene, it->second, x, y));
        }
        return events;
    }
    const auto modal = detail::modal_boundary(scene);
    std::vector<const control*> candidates;
    for (std::size_t index = 0; index < scene.controls.size(); ++index) {
        const auto& candidate = scene.controls[index];
        if (candidate.enabled && detail::within(scene, index, modal) && detail::pointer_target(candidate) &&
            detail::clipped_bounds(candidate).contains(x, y))
            candidates.push_back(&candidate);
    }
    std::ranges::stable_sort(candidates, {}, &control::layer);
    std::vector<const control*> hovered;
    for (auto it = candidates.rbegin(); it != candidates.rend(); ++it) {
        const auto* candidate = *it;
        const bool wheel = candidate->type == "selection_wheel";
        if (detail::transparent_tooltip(*candidate) ||
            (wheel && !mapping_flag(candidate->properties, "consume_event", true))) {
            hovered.push_back(candidate);
        } else {
            hovered.push_back(target(scene, candidate, x, y));
            break;
        }
    }
    const auto exitHover = [&](const input_event& previous) {
        if (previous.property == "#hover_slice") {
            auto reset = previous;
            reset.phase = input_phase::change;
            events.push_back(std::move(reset));
        }
        auto left = previous;
        left.property.clear();
        left.action.clear();
        events.push_back(std::move(left));
    };
    for (const auto& previous : hover_)
        if (!std::ranges::any_of(hovered, [&](const control* item) { return item->path == previous.path; }))
            exitHover(previous);
    std::vector<input_event> next;
    for (const auto* item : hovered) {
        if (item->type == "selection_wheel") {
            const auto slice = detail::wheel_pointer_slice(*item, x, y);
            if (slice != item->wheel_slice)
                events.push_back(wheel_event(*item, input_phase::change, slice, "hover_button_name", pointer, x, y));
            next.push_back(wheel_event(*item, input_phase::hover_leave, -1, "hover_button_name", pointer, x, y));
        } else {
            next.push_back(event(*item, input_phase::hover_leave, pointer, x, y));
        }
        if (std::ranges::find(hover_, item->path, &input_event::path) != hover_.end())
            continue;
        events.push_back(event(*item, input_phase::hover_enter, pointer, x, y));
        const auto* select = item->properties.Find("slider_select_on_hover");
        if (item->type == "slider" && select && select->BoolOr())
            append(events, focus(scene, item));
    }
    hover_ = std::move(next);
    if (auto it = captures_.find(pointer); it != captures_.end())
        append(events, drag(scene, it->second, x, y));
    return events;
}

std::vector<input_event> input_router::leave() {
    std::vector<input_event> events;
    for (auto& previous : hover_) {
        if (previous.property == "#hover_slice") {
            auto reset = previous;
            reset.phase = input_phase::change;
            events.push_back(std::move(reset));
            previous.property.clear();
            previous.action.clear();
        }
        events.push_back(std::move(previous));
    }
    hover_.clear();
    return events;
}

std::vector<input_event> input_router::release(const frame& scene, int pointer, float x, float y) {
    auto it = captures_.find(pointer);
    if (it == captures_.end())
        return {};
    auto held = std::move(it->second);
    captures_.erase(it);
    std::vector<input_event> result;
    move_gestures(scene, held, x, y, result);
    end_gestures(held, input_phase::scroll_gesture_end, result);
    if (held.event.path.empty())
        return result;
    const auto* c = lookup(scene, held.event.path);
    if (!c || held.swiped) {
        held.event.phase = input_phase::cancel;
        result.push_back(std::move(held.event));
        return result;
    }
    append(result, drag(scene, held, x, y));
    c = lookup(scene, held.event.path);
    auto released = event(*c, input_phase::release, pointer, x, y);
    const auto* under = target(scene, x, y);
    if (scene.mode == input_mode::touch && under && under->path == c->path && held.kind == capture_kind::button) {
        if (!editing_.empty() && editing_ != c->path)
            append(result, select_edit(scene, false));
        if (c->type == "edit_box" && edit_interaction(*c, "button.menu_select", scene.mode, true)) {
            if (editing_.empty()) {
                editing_ = c->path;
                result.push_back(event(*c, input_phase::select, pointer, x, y));
            }
            released.place_caret = editing_ == c->path;
        }
    }
    result.push_back(std::move(released));
    if (held.kind == capture_kind::button) {
        if (under && under->path == c->path && c->type != "edit_box") {
            if (c->type == "selection_wheel") {
                if (const auto slice = detail::wheel_pointer_slice(*c, x, y); slice >= 0)
                    result.push_back(wheel_event(*c, input_phase::activate, slice, "select_button_name", pointer, x, y));
            } else {
                result.push_back(event(*c, input_phase::activate, pointer, x, y));
            }
        }
    }
    return result;
}

std::vector<input_event> input_router::cancel(int pointer) {
    auto it = captures_.find(pointer);
    if (it == captures_.end())
        return {};
    std::vector<input_event> result;
    end_gestures(it->second, input_phase::scroll_gesture_cancel, result);
    if (!it->second.event.path.empty()) {
        it->second.event.phase = input_phase::cancel;
        result.push_back(std::move(it->second.event));
    }
    captures_.erase(it);
    return result;
}

std::vector<input_event> input_router::navigate(const frame& scene, focus_direction direction) {
    if (!editing_.empty()) {
        switch (direction) {
        case focus_direction::left:
            return key(scene, edit_key::left);
        case focus_direction::right:
            return key(scene, edit_key::right);
        case focus_direction::up:
            return key(scene, edit_key::up);
        case focus_direction::down:
            return key(scene, edit_key::down);
        default: {
            auto out = select_edit(scene, false);
            if (editing_.empty())
                append(out, navigate(scene, direction));
            return out;
        }
        }
    }
    const auto current = detail::find_path(scene, focus_);
    if (detail::focusable(scene, current, detail::modal_boundary(scene))) {
        const auto& c = scene.controls[current];
        if (c.type == "slider") {
            const bool increase =
                c.slider_vertical ? direction == focus_direction::down : direction == focus_direction::right;
            const bool decrease =
                c.slider_vertical ? direction == focus_direction::up : direction == focus_direction::left;
            if (increase || decrease) {
                const auto steps = detail::slider_steps(c.properties, c.property_bag);
                const auto old = detail::slider_value(c.property_bag);
                const auto next = std::clamp(old + (increase ? 1. : -1.) * (steps > 1 ? 1. : .01), 0.,
                                             steps > 1 ? steps - 1 : 1.);
                if (next == old)
                    return {};
                auto e = change(c, "#slider_value", value(next));
                e.action =
                    property(c, increase ? "slider_small_increase_button" : "slider_small_decrease_button");
                return {std::move(e)};
            }
        }
    }
    if (current != no_control && detail::wheel_supports_iteration(scene.mode)) {
        const auto& node = scene.controls[current];
        if (node.type == "selection_wheel" &&
            (direction == focus_direction::left || direction == focus_direction::right)) {
            const bool clockwise = direction == focus_direction::right;
            if (!property(node, clockwise ? "iterate_right_button_name" : "iterate_left_button_name").empty()) {
                const auto next = detail::wheel_step(node.wheel_slice, detail::wheel_slice_count(node.properties), clockwise);
                if (next != node.wheel_slice)
                    return {wheel_event(node, input_phase::change, next, "hover_button_name")};
                return {};
            }
        }
    }
    const auto next = detail::next_focus(scene, current, direction, remembered_);
    if (next == no_control)
        return focus(scene, nullptr);
    const auto& target = scene.controls[next];
    auto events = focus(scene, &target);
    const auto* scroll = owner(scene, &target, "scroll_view");
    if (events.empty() || !scroll || !scroll->enabled || scroll->scroll_horizontal || scroll->scroll_range <= 0)
        return events;

    const auto& bounds = scroll->bounds;
    const float above = std::max(0.f, bounds.y - target.bounds.y);
    const float below = std::max(0.f, target.bounds.y + target.bounds.height - bounds.y - bounds.height);
    if (above <= .125f && below <= .125f)
        return events;

    double padding = 20;
    if (const auto* screen = owner(scene, scroll, "screen")) {
        if (const auto* delta = screen->properties.Find("vertical_scroll_delta")) {
            const double amount = delta->IsBool() ? double(delta->BoolOr()) : delta->NumberOr(padding);
            if (std::isfinite(amount))
                padding = amount;
        }
    }
    const double adjustment = above > below ? -(above + padding) : below + padding;
    const auto offset = std::clamp(scroll->scroll_offset + adjustment, 0.0, double(scroll->scroll_range));
    if (offset != scroll->scroll_offset)
        events.push_back(change(*scroll, "#scroll_offset", value(offset)));
    return events;
}

std::vector<input_event> input_router::analog(const frame& scene, float x, float y) {
    const auto* c = lookup(scene, focus_);
    if (!c || c->type != "selection_wheel" || !std::isfinite(x) || !std::isfinite(y))
        return {};
    const auto* screen = owner(scene, c, "screen");
    bool screenCentered = false;
    if (scene.mode == input_mode::gamepad && screen) {
        const auto boundary = detail::modal_boundary(scene);
        const auto* modal = boundary == no_control ? nullptr : &scene.controls[boundary];
        screenCentered =
            mapping_flag(screen->properties, "gamepad_cursor_deflection_mode", false) ||
            (modal && mapping_flag(modal->properties, "modal", false) && mapping_flag(modal->properties, "gamepad_deflection_mode", false));
    }
    int slice = -1;
    if (screenCentered) {
        const auto& bounds = screen->bounds;
        const float dx = x - (bounds.x + bounds.width * .5f), dy = y - (bounds.y + bounds.height * .5f);
        const auto count = detail::wheel_slice_count(c->properties);
        if (count > 0 && dx * dx + dy * dy > 1.f)
            slice = detail::wheel_angle_slice(dx, dy, count);
    } else {
        slice = detail::wheel_pointer_slice(*c, x, y);
    }
    if (slice == c->wheel_slice)
        return {};
    return {wheel_event(*c, input_phase::change, slice,
                        screenCentered && slice >= 0 ? "analog_button_name" : "hover_button_name", 0, x, y)};
}

std::vector<input_event> input_router::activate(const frame& scene) {
    const auto* c = lookup(scene, focus_);
    if (!c || !detail::focusable(*c))
        return {};
    if (c->type == "edit_box") {
        const bool selecting = editing_ != c->path;
        if (!edit_interaction(*c, "button.menu_ok", scene.mode, selecting))
            return {};
        return select_edit(scene, selecting);
    }
    if (c->type == "selection_wheel") {
        if (c->wheel_slice < 0)
            return {};
        return {wheel_event(*c, input_phase::activate, c->wheel_slice, "select_button_name")};
    }
    return {event(*c, input_phase::activate)};
}

std::vector<input_event> input_router::select_edit(const frame& scene, bool selected) {
    if (!selected) {
        if (editing_.empty())
            return {};
        if (const auto* c = lookup(scene, editing_)) {
            const bool authored = mapping_flag(c->properties, "can_be_deselected", true);
            if (!mapping_flag(c->property_bag, "#can_be_deselected", authored))
                return {};
        }
        return {{input_phase::deselect, std::exchange(editing_, {})}};
    }
    const auto* c = lookup(scene, focus_);
    if (!c || c->type != "edit_box" || editing_ == c->path)
        return {};
    std::vector<input_event> out;
    if (!editing_.empty()) {
        append(out, select_edit(scene, false));
        if (!editing_.empty())
            return out;
    }
    editing_ = c->path;
    out.push_back(event(*c, input_phase::select));
    return out;
}

std::vector<input_event> input_router::text(const frame& scene, std::string_view text) {
    if (text.empty())
        return {};
    std::vector<input_event> out;
    if (editing_.empty())
        out = select_edit(scene, true);
    const auto* c = lookup(scene, editing_);
    if (!c || c->type != "edit_box")
        return out;
    const bool submit = (text.starts_with('\r') || text.starts_with('\n')) && !edit_allows_newline(*c);
    auto result = event(*c, submit ? input_phase::text_submit : input_phase::text);
    result.text = text;
    out.push_back(std::move(result));
    return out;
}

std::vector<input_event> input_router::replace_text(const frame& scene, std::string_view text) {
    std::vector<input_event> out;
    if (editing_.empty())
        out = select_edit(scene, true);
    const auto* c = lookup(scene, editing_);
    if (!c || c->type != "edit_box")
        return out;
    auto replacement = event(*c, input_phase::text);
    replacement.text = text;
    replacement.replace_text = true;
    out.push_back(std::move(replacement));
    return out;
}

std::vector<input_event> input_router::backspace(const frame& scene) {
    if (editing_.empty()) {
        auto out = select_edit(scene, true);
        if (editing_.empty())
            return out;
        append(out, key(scene, edit_key::backspace));
        return out;
    }
    return key(scene, edit_key::backspace);
}

std::vector<input_event> input_router::key(const frame& scene, edit_key command, bool extend) {
    const auto* c = editing_.empty() ? nullptr : lookup(scene, editing_);
    if (!c || c->type != "edit_box")
        return {};
    if (command == edit_key::escape)
        return select_edit(scene, false);
    if (command == edit_key::submit || (command == edit_key::enter && !edit_allows_newline(*c)))
        return {event(*c, input_phase::text_submit)};
    auto result = event(*c, input_phase::text);
    result.command = static_cast<int>(command);
    result.erase = command == edit_key::backspace;
    result.extend = extend;
    return {std::move(result)};
}

std::vector<input_event> input_router::button(const frame& scene, std::string_view id, bool down) {
    std::vector<input_event> events;
    const auto boundary = detail::modal_boundary(scene);
    const auto focusIndex = focus_.empty() ? no_control : detail::find_path(scene, focus_);
    // Deepest controls get the first chance to handle the button, so walk the tree backwards.
    for (auto i = scene.controls.size(); i-- > 0;) {
        const auto& node = scene.controls[i];
        if (!node.enabled || !detail::within(scene, i, boundary))
            continue;
        for (const auto& entry : mappings_of(node)) {
            const auto mapping = read_mapping(entry);
            if (!mapping || mapping->from != id || !mode_matches(entry, scene.mode) ||
                (down ? !mapping->select : !mapping->deselect))
                continue;
            if (!down && mapping->select && !entry.Find("handle_deselect"))
                continue; // by default a mapping fires once, when the button goes down
            bool applies = mapping->type == "global";
            if (mapping->type == "focused" && focusIndex != no_control)
                applies =
                    mapping->scope == "controller" ? detail::within(scene, focusIndex, i) : focusIndex == i;
            if (!applies)
                continue;
            auto e = event(node, input_phase::activate);
            e.action = std::string(mapping->to);
            events.push_back(std::move(e));
            if (mapping->consume)
                return events;
        }
    }
    return events;
}

std::vector<input_event> input_router::scroll(const frame& scene, float x, float y, float amount) {
    return scroll(scene, x, y, 0, amount);
}

static const control* scroll_target(const frame& scene, float x, float y) {
    const auto modal = detail::modal_boundary(scene);
    const control* best = nullptr;
    for (std::size_t i = 0; i < scene.controls.size(); ++i) {
        const auto& c = scene.controls[i];
        if (detail::within(scene, i, modal) && c.enabled && c.type == "scroll_view" &&
            c.bounds.contains(x, y) && c.clip.contains(x, y) && (!best || c.layer >= best->layer))
            best = &c;
    }
    return best;
}

std::vector<input_event> input_router::wheel(const frame& scene, float x, float y, float notches) {
    const auto* view = scroll_target(scene, x, y);
    if (!view || view->scroll_range <= 0)
        return {};
    const auto* speed = view->properties.Find("scroll_speed");
    const float delta =
        -notches * static_cast<float>(std::clamp(speed ? speed->NumberOr(16.) : 16., 0., 65536.));
    if (!std::isfinite(delta) || delta == 0)
        return {};
    auto result = event(*view, input_phase::scroll, 0, x, y);
    result.wheel = delta;
    return {std::move(result)};
}

std::vector<input_event> input_router::scroll(const frame& scene, float x, float y, float horizontal,
                                              float vertical) {
    const auto* best = scroll_target(scene, x, y);
    if (!best)
        return {};
    const auto amount = best->scroll_horizontal ? horizontal : vertical;
    if (!std::isfinite(amount) || amount == 0)
        return {};
    auto result = event(*best, input_phase::scroll, 0, x, y);
    result.wheel = amount;
    return {std::move(result)};
}

std::vector<input_event> input_router::reconcile(const frame& scene) {
    std::vector<input_event> result;
    const auto modal = detail::modal_boundary(scene);
    if (!focus_.empty() && !detail::focusable(scene, detail::find_path(scene, focus_), modal))
        result = focus(scene, nullptr);
    if (!editing_.empty() && !lookup(scene, editing_))
        result.push_back({input_phase::deselect, std::exchange(editing_, {})});
    std::erase_if(hover_, [&](const auto& previous) {
        if (lookup(scene, previous.path))
            return false;
        result.push_back(previous);
        return true;
    });
    for (auto it = captures_.begin(); it != captures_.end();) {
        auto& held = it->second;
        std::erase_if(held.gestures, [&](const auto& gesture) {
            if (scene.mode == input_mode::touch && lookup(scene, gesture.path))
                return false;
            result.push_back({input_phase::scroll_gesture_cancel, gesture.path, {}, {}, -1, it->first});
            return true;
        });
        if (!held.event.path.empty() && !lookup(scene, held.event.path)) {
            held.event.phase = input_phase::cancel;
            result.push_back(std::move(held.event));
            held.event = {input_phase::press, {}, {}, {}, -1, it->first};
        }
        if (held.event.path.empty() && held.gestures.empty())
            it = captures_.erase(it);
        else
            ++it;
    }
    return result;
}

}
