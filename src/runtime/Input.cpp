#include "jsonui/detail/InputNavigation.hpp"
#include "jsonui/detail/SelectionWheel.hpp"
#include "jsonui/detail/Slider.hpp"
#include "jsonui/detail/WidgetState.hpp"
#include <jsonui/jsonui.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <optional>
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

bool integer_flag(const control& node, const char* name, bool fallback = false) {
    const auto* entry = node.properties.Find(name);
    return entry ? entry->BoolOr(entry->Integer().value_or(fallback) != 0) : fallback;
}

input_event event(const control& c, input_phase phase, int pointer = 0, float x = 0, float y = 0) {
    return {phase, c.path, property(c, "button_id"), c.collection, c.index, pointer, x, y};
}

bool uses_gamepad(input_mode mode) {
    return mode == input_mode::gamepad || mode == input_mode::gamepad_and_mouse;
}

const value* button_mapping(const control& c, std::string_view source, bool gamepad, bool active,
                            bool doubled = false) {
    const auto* mappings = c.properties.Find("button_mappings");
    if (!mappings || !mappings->IsArray())
        return nullptr;
    for (const auto& mapping : mappings->array) {
        const auto* from = mapping.Find("from_button_id");
        const auto* type = mapping.Find("mapping_type");
        const auto* to = mapping.Find("to_button_id");
        const auto* ignored = mapping.Find("ignored");
        const auto* input = mapping.Find("input_mode_condition");
        if (!from || !from->IsString() || from->string != source || !type || !type->IsString() || !to ||
            !to->IsString() || to->string.empty() || (ignored && ignored->BoolOr(false)))
            continue;
        if (input && input->IsString() &&
            ((input->string == "gamepad" && !gamepad) || (input->string == "not_gamepad" && gamepad)))
            continue;
        const auto& kind = type->string;
        if (doubled ? kind == "double_pressed"
                    : kind == "pressed" || kind == "global" || (active && kind == "focused"))
            return &mapping;
    }
    return nullptr;
}

void apply_mapping(input_event& event, const value& mapping) {
    event.action = mapping.Find("to_button_id")->string;
    event.source_button = mapping.Find("from_button_id")->string;
    const auto* select = mapping.Find("handle_select");
    const auto* deselect = mapping.Find("handle_deselect");
    event.handle_select = !select || select->BoolOr(true);
    event.handle_deselect = !deselect || deselect->BoolOr(true);
    event.interacted = true;
}

std::vector<std::string> hover_actions(const control& c) {
    std::vector<std::string> actions;
    const auto* mappings = c.properties.Find("button_mappings");
    if (!mappings || !mappings->IsArray())
        return actions;
    for (const auto& mapping : mappings->array) {
        const auto* from = mapping.Find("from_button_id");
        const auto* type = mapping.Find("mapping_type");
        const auto* to = mapping.Find("to_button_id");
        const auto* ignored = mapping.Find("ignored");
        if (from && from->IsString() && !from->string.empty())
            continue;
        if (ignored && ignored->BoolOr(false))
            continue;
        if (type && type->StringOr("") == "pressed" && to && to->IsString() && !to->string.empty())
            actions.push_back(to->string);
    }
    return actions;
}

void emit_hover(std::vector<input_event>& events, input_event transition,
                const std::vector<std::string>& actions) {
    if (actions.empty()) {
        events.push_back(std::move(transition));
        return;
    }
    for (const auto& action : actions) {
        transition.action = action;
        events.push_back(transition);
    }
}

input_event change(const control& c, std::string_view key, value data, int pointer = 0, float x = 0,
                   float y = 0) {
    auto result = event(c, input_phase::change, pointer, x, y);
    result.property = key;
    result.data = std::move(data);
    return result;
}

std::optional<input_event> toggle_change(const control& c, bool target) {
    const auto* current = c.property_bag.Find("#toggle_state");
    const auto* initial = c.properties.Find("toggle_default_state");
    const bool checked = current ? current->BoolOr(false) : initial && initial->BoolOr(false);
    if (checked == target)
        return std::nullopt;
    const auto* radio = c.properties.Find("radio_toggle_group");
    auto result = change(c, "#toggle_state", value(target || (radio && radio->BoolOr(false))));
    result.action.clear();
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
    if (!node)
        return nullptr;
    for (auto index = detail::find_path(scene, node->path); index != no_control;
         index = detail::parent_of(scene, index)) {
        if (scene.controls[index].type == type)
            return &scene.controls[index];
    }
    return nullptr;
}

bool accepts_wheel(const control& node, float x, float y) {
    if (integer_flag(node, "always_handle_scrolling"))
        return true;
    const auto contains = [x, y](const std::optional<rect>& bounds) {
        return bounds && x >= bounds->x && x <= bounds->x + bounds->width && y >= bounds->y &&
               y <= bounds->y + bounds->height;
    };
    return node.scroll_wheel ? contains(node.scroll_wheel->viewport) || contains(node.scroll_wheel->track)
                             : node.bounds.contains(x, y) && node.clip.contains(x, y);
}

bool listens_to_touch_independently(const control& node) {
    return integer_flag(node, "always_listen_to_input") && integer_flag(node, "always_handle_pointer");
}

bool defines_wheel_modal(const control& node) {
    if (!integer_flag(node, "modal"))
        return false;
    // These control types construct the native input component that owns the modal flag.
    constexpr std::array<std::string_view, 15> types{
        "button",          "dropdown", "edit_box",     "image_cycler", "input_panel",
        "label_cycler",    "screen",   "scroll_track", "scroll_view",  "scrollbar_box",
        "selection_wheel", "slider",   "slider_box",   "toggle",       "tooltip_trigger"};
    return std::ranges::contains(types, node.type);
}

std::size_t wheel_modal(const frame& scene) {
    auto active = no_control;
    for (std::size_t i = 0; i < scene.controls.size(); ++i) {
        const auto& node = scene.controls[i];
        if (defines_wheel_modal(node) && (active == no_control || node.layer > scene.controls[active].layer))
            active = i;
    }
    return active;
}

std::size_t wheel_modal_owner(const frame& scene, std::size_t index) {
    for (; index != no_control; index = detail::parent_of(scene, index)) {
        if (defines_wheel_modal(scene.controls[index]))
            return index;
    }
    return no_control;
}

std::vector<input_event> scroll_displacement(const control& target, float x, float y, float horizontal,
                                             float vertical) {
    const float amount = target.scroll_horizontal ? horizontal : vertical;
    if (amount == 0.f || !std::isfinite(amount))
        return {};
    auto result = event(target, input_phase::scroll, 0, x, y);
    result.wheel = amount;
    return {std::move(result)};
}

const control* target(const frame& scene, const control* hit, float x, float y) {
    if (const auto* slider = owner(scene, hit, "slider");
        slider && (hit == slider || hit->type == "slider_box" || slider->slider_thumb.contains(x, y)))
        return slider;

    if (hit && hit->type == "scroll_view") {
        const auto scrollIndex = detail::find_path(scene, hit->path);
        for (std::size_t i = 0; i < scene.controls.size(); ++i) {
            const auto& node = scene.controls[i];
            if (!node.enabled || node.scroll_track.height <= 0 || !node.clip.contains(x, y) ||
                !node.scroll_track.contains(x, y) || !detail::within(scene, i, scrollIndex))
                continue;
            if (owner(scene, &node, "scroll_view") == hit)
                return &node;
        }
    }
    return hit;
}

const control* target(const frame& scene, float x, float y) {
    return target(scene, scene.hit_test(x, y), x, y);
}

bool passes_pointer_move(const control& node) {
    if (node.type == "selection_wheel") {
        const auto* consume = node.properties.Find("consume_event");
        return consume && !consume->BoolOr(consume->Integer().value_or(1) != 0);
    }
    return detail::transparent_tooltip(node);
}

std::vector<const control*> pointer_move_targets(const frame& scene, float x, float y) {
    const auto* hit = scene.hit_test(x, y);
    if (!hit)
        return {};
    if (!passes_pointer_move(*hit))
        return {target(scene, hit, x, y)};

    std::vector<const control*> candidates;
    const auto modal = detail::modal_boundary(scene);
    for (std::size_t i = 0; i < scene.controls.size(); ++i) {
        const auto& node = scene.controls[i];
        if (detail::within(scene, i, modal) && detail::pointer_candidate(node, x, y))
            candidates.push_back(&node);
    }
    std::ranges::sort(candidates, [](const auto* a, const auto* b) {
        if (a->layer != b->layer)
            return a->layer > b->layer;
        return a > b;
    });
    const auto stop = std::ranges::find_if(candidates, [](const auto* node) {
        return !passes_pointer_move(*node);
    });
    if (stop != candidates.end()) {
        *stop = target(scene, *stop, x, y);
        candidates.erase(stop + 1, candidates.end());
    }
    return candidates;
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
    if (!std::isfinite(x) || !std::isfinite(y))
        return {};
    const auto* c = lookup(scene, held.event.path);
    if (!c)
        return {};
    if (held.slider && c->type == "slider") {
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
    if (held.scrollbar && c->scroll_track.height > 0) {
        const auto* scroll = owner(scene, c, "scroll_view");
        const bool horizontal = c->scroll_horizontal;
        const float trackLength = horizontal ? c->scroll_track.width : c->scroll_track.height;
        if (!scroll || trackLength <= 0 || c->scroll_max <= 0)
            return {};
        const float position = horizontal ? x : y;
        const float delta = position - held.offset;
        held.offset = position;
        const float contentLength = c->scroll_max + c->scroll_viewport_length;
        const double offset =
            std::clamp(held.last_value + delta * (contentLength / trackLength), 0.0, double(c->scroll_max));
        if (std::abs(offset - held.last_value) <= 1.e-5)
            return {};
        held.last_value = offset;
        return {change(*scroll, "#scroll_offset", value(offset), held.event.pointer, x, y)};
    }
    return {};
}

std::vector<input_event> input_router::press(const frame& scene, int pointer, float x, float y) {
    return press(scene, pointer, x, y, std::chrono::steady_clock::now());
}

std::vector<input_event> input_router::press(const frame& scene, int pointer, float x, float y,
                                             std::chrono::steady_clock::time_point time) {
    auto events = cancel(pointer);
    std::erase_if(previous_presses_, [&](const auto& entry) {
        return time < entry.second.time || time - entry.second.time >= std::chrono::milliseconds(500);
    });
    capture held;
    held.event = {input_phase::press, {}, {}, {}, -1, pointer, x, y};
    constexpr auto source = "button.menu_select";
    const auto* c = target(scene, x, y);
    if (c) {
        if (detail::focusable(*c))
            append(events, focus(scene, c));
        held.event = event(*c, input_phase::press, pointer, x, y);
        held.slider = c->type == "slider";
        held.scrollbar = c->scroll_track.height > 0;
        const bool active = focus_ == c->path || std::ranges::any_of(hover_, [&](const auto& current) {
                                return current.leave.path == c->path;
                            });
        const auto gamepad = uses_gamepad(scene.mode);
        const auto* mapping = button_mapping(*c, source, gamepad, active);
        if (const auto* doubled = button_mapping(*c, source, gamepad, active, true)) {
            bool repeat = false;
            if (const auto previous = previous_presses_.find(c->path); previous != previous_presses_.end()) {
                const float dx = x - previous->second.x;
                const float dy = y - previous->second.y;
                repeat = dx * dx + dy * dy < 100;
            }
            if (repeat) {
                mapping = doubled;
                previous_presses_.erase(c->path);
            } else {
                previous_presses_.insert_or_assign(c->path, pointer_press{time, x, y});
            }
        } else {
            previous_presses_.erase(c->path);
        }
        if (mapping) {
            apply_mapping(held.event, *mapping);
            if (const auto* refusal = mapping->Find("button_up_right_of_first_refusal"))
                held.release_outside = refusal->BoolOr(false);
        }
        if (held.slider) {
            held.last_value = detail::slider_value(c->property_bag);
            if (c->slider_thumb.contains(x, y)) {
                const auto& thumb = c->slider_thumb;
                held.offset = c->slider_vertical ? y - (thumb.y + thumb.height * .5f)
                                                 : x - (thumb.x + thumb.width * .5f);
            }
        }
        events.push_back(held.event);
        if (held.scrollbar) {
            const bool horizontal = c->scroll_horizontal;
            held.offset = horizontal ? x : y;
            if (const auto* scroll = owner(scene, c, "scroll_view")) {
                held.last_value = scroll->scroll_offset;
                if (!c->bounds.contains(x, y)) {
                    const auto& track = c->scroll_track;
                    const float distance = held.offset - (horizontal ? track.x : track.y);
                    const float length = horizontal ? track.width : track.height;
                    const float fraction = length > .5f ? distance / length : 1.f;
                    const float viewportLength = c->scroll_viewport_length;
                    const float offset =
                        std::clamp(fraction * (c->scroll_max + viewportLength) - viewportLength * .5f, 0.f,
                                   c->scroll_max);
                    if (offset != held.last_value) {
                        held.last_value = offset;
                        events.push_back(
                            change(*scroll, "#scroll_offset", value(double(offset)), pointer, x, y));
                    }
                }
            }
        }
    }
    if (scene.mode == input_mode::touch) {
        held.gesture_x = x;
        held.gesture_y = y;
        const auto* thumbOwner = held.scrollbar ? owner(scene, c, "scroll_view") : nullptr;
        const auto qualifies = [&](const control& scroll) {
            if (!scroll.enabled || (!scroll.scroll_gesture && !scroll.touch_scrollbar) ||
                !scroll.clip.contains(x, y) || !scroll.bounds.contains(x, y))
                return false;
            const auto* mapping = button_mapping(scroll, source, false, focus_ == scroll.path);
            return mapping &&
                   mapping->Find("to_button_id")->string == property(scroll, "scrollbar_touch_button");
        };
        const auto begin = [&](const control& scroll) {
            if (std::ranges::any_of(captures_, [&](const auto& entry) {
                    return std::ranges::contains(entry.second.gestures, scroll.path, &scroll_capture::path);
                }))
                return;
            held.gestures.push_back({scroll.path, &scroll == thumbOwner});
            events.push_back(event(scroll, input_phase::scroll_gesture_begin, pointer, x, y));
        };
        if (c && !held.slider && !held.scrollbar) {
            for (auto index = detail::find_path(scene, c->path); index != no_control;
                 index = detail::parent_of(scene, index)) {
                const auto& scroll = scene.controls[index];
                if (!qualifies(scroll))
                    continue;
                if (!listens_to_touch_independently(scroll))
                    begin(scroll);
                break;
            }
        }
        // These scroll views receive the mapped press in their own input pass.
        for (const auto& scroll : scene.controls)
            if (listens_to_touch_independently(scroll) && qualifies(scroll))
                begin(scroll);
    }
    if (c || !held.gestures.empty()) {
        auto& stored = captures_.insert_or_assign(pointer, std::move(held)).first->second;
        append(events, drag(scene, stored, x, y));
    }
    return events;
}

std::vector<input_event> input_router::move(const frame& scene, int pointer, float x, float y) {
    std::vector<input_event> events;
    const auto hits = pointer_move_targets(scene, x, y);
    std::erase_if(hover_, [&](const auto& previous) {
        if (std::ranges::any_of(hits, [&](const auto* node) {
                return node->path == previous.leave.path;
            }))
            return false;
        if (const auto* wheel = lookup(scene, previous.leave.path);
            wheel && wheel->type == "selection_wheel" && wheel->wheel_slice >= 0)
            events.push_back(
                wheel_event(*wheel, input_phase::change, -1, "hover_button_name", pointer, x, y));
        auto left = previous.leave;
        left.pointer = pointer;
        left.x = x;
        left.y = y;
        emit_hover(events, std::move(left), previous.actions);
        return true;
    });
    for (const auto* hovered : hits) {
        if (hovered->type == "selection_wheel") {
            const auto slice = detail::wheel_pointer_slice(*hovered, x, y);
            if (slice != hovered->wheel_slice)
                events.push_back(
                    wheel_event(*hovered, input_phase::change, slice, "hover_button_name", pointer, x, y));
        }
        const auto previous = std::ranges::find_if(hover_, [&](const auto& target) {
            return target.leave.path == hovered->path;
        });
        if (previous != hover_.end()) {
            previous->leave.collection = hovered->collection;
            previous->leave.index = hovered->index;
            previous->leave.pointer = pointer;
            previous->leave.x = x;
            previous->leave.y = y;
            continue;
        }
        input_event left{input_phase::hover_leave, hovered->path, {}, hovered->collection,
                         hovered->index,           pointer,       x,  y};
        auto actions = hover_actions(*hovered);
        auto enter = left;
        enter.phase = input_phase::hover_enter;
        emit_hover(events, std::move(enter), actions);
        hover_.push_back({std::move(left), std::move(actions)});
        const auto* select = hovered->properties.Find("slider_select_on_hover");
        if (hovered->type == "slider" && select && select->BoolOr(false))
            append(events, focus(scene, hovered));
    }
    if (const auto it = captures_.find(pointer); it != captures_.end()) {
        auto& held = it->second;
        if (std::isfinite(x) && std::isfinite(y)) {
            const float dx = std::exchange(held.gesture_x, x) - x;
            const float dy = std::exchange(held.gesture_y, y) - y;
            for (auto& gesture : held.gestures) {
                const auto index = detail::find_path(scene, gesture.path);
                if (index == no_control || gesture.direct_thumb)
                    continue;
                const auto& scroll = scene.controls[index];
                const float delta = scroll.scroll_horizontal ? dx : dy;
                if (!scroll.enabled || !scroll.scroll_gesture || !scroll.scroll_gesture_motion ||
                    !integer_flag(scroll, "hover_enabled", true) || delta == 0.f || !std::isfinite(delta))
                    continue;
                gesture.distance += std::abs(delta);
                held.swiped |= gesture.distance > 5.f;
                auto movement = event(scroll, input_phase::scroll_gesture_move, pointer, x, y);
                movement.wheel = delta;
                events.push_back(std::move(movement));
            }
        }
        append(events, drag(scene, held, x, y));
    }
    return events;
}

std::vector<input_event> input_router::leave() {
    std::vector<input_event> events;
    for (auto& previous : hover_)
        emit_hover(events, std::move(previous.leave), previous.actions);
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
    end_gestures(result, held);
    if (held.event.path.empty())
        return result;
    append(result, drag(scene, held, x, y));
    const auto* c = lookup(scene, held.event.path);
    if (!c || held.swiped) {
        held.event.phase = input_phase::cancel;
        held.event.interacted = false;
        result.push_back(std::move(held.event));
        return result;
    }
    const auto* under = target(scene, x, y);
    const bool inside = under && under->path == c->path;
    result.push_back(event(*c, input_phase::release, pointer, x, y));
    if (!held.event.source_button.empty() && (inside || held.release_outside)) {
        result.back().action = held.event.action;
        result.back().source_button = held.event.source_button;
        result.back().handle_select = held.event.handle_select;
        result.back().handle_deselect = held.event.handle_deselect;
    }
    if (inside && !held.slider && !held.scrollbar) {
        if (c->type == "selection_wheel") {
            const auto slice = detail::wheel_pointer_slice(*c, x, y);
            if (slice >= 0)
                result.push_back(
                    wheel_event(*c, input_phase::activate, slice, "select_button_name", pointer, x, y));
        } else {
            auto activated = result.back();
            activated.phase = input_phase::activate;
            result.push_back(std::move(activated));
        }
    }
    return result;
}

std::vector<input_event> input_router::cancel(int pointer) {
    auto it = captures_.find(pointer);
    if (it == captures_.end())
        return {};
    auto held = std::move(it->second);
    captures_.erase(it);
    std::vector<input_event> result;
    end_gestures(result, held);
    if (!held.event.path.empty()) {
        held.event.phase = input_phase::cancel;
        held.event.interacted = false;
        result.push_back(std::move(held.event));
    }
    return result;
}

void input_router::end_gestures(std::vector<input_event>& events, capture& held) {
    for (auto& gesture : held.gestures)
        events.push_back(
            {input_phase::scroll_gesture_end, std::move(gesture.path), {}, {}, -1, held.event.pointer});
}

std::vector<input_event> input_router::navigate(const frame& scene, focus_direction direction) {
    const auto current = detail::find_path(scene, focus_);
    if (detail::focusable(scene, current, detail::modal_boundary(scene))) {
        const auto& c = scene.controls[current];
        if (detail::directional_toggling_enabled(c) &&
            (direction == focus_direction::left || direction == focus_direction::right)) {
            const auto* mapping = button_mapping(
                c, direction == focus_direction::left ? "button.menu_left" : "button.menu_right",
                uses_gamepad(scene.mode), true);
            if (mapping) {
                const auto target =
                    detail::directional_toggle_target(c, mapping->Find("to_button_id")->string);
                if (target)
                    if (auto input = toggle_change(c, *target)) {
                        apply_mapping(*input, *mapping);
                        return {std::move(*input)};
                    }
            }
        }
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
        if (c.type == "selection_wheel" && detail::wheel_supports_iteration(scene.mode) &&
            (direction == focus_direction::left || direction == focus_direction::right)) {
            const bool clockwise = direction == focus_direction::right;
            const auto iterate =
                property(c, clockwise ? "iterate_right_button_name" : "iterate_left_button_name");
            if (!iterate.empty()) {
                const auto next =
                    detail::wheel_step(c.wheel_slice, detail::wheel_slice_count(c.properties), clockwise);
                if (next != c.wheel_slice)
                    return {wheel_event(c, input_phase::change, next, "hover_button_name")};
                return {};
            }
        }
    }
    const auto next = detail::next_focus(scene, current, direction, remembered_);
    if (next == no_control)
        return focus(scene, nullptr);
    const auto& target = scene.controls[next];
    auto events = focus(scene, &target);
    if (events.empty())
        return events;
    const auto* scroll = owner(scene, &target, "scroll_view");
    if (!scroll || !scroll->enabled || scroll->scroll_horizontal || scroll->scroll_range <= 0.f)
        return events;

    const auto& bounds = scroll->bounds;
    const float above = std::max(0.f, bounds.y - target.bounds.y);
    const float below = std::max(0.f, target.bounds.y + target.bounds.height - bounds.y - bounds.height);
    if (above <= .125f && below <= .125f)
        return events;

    double padding = 20.0;
    if (const auto* screen = owner(scene, scroll, "screen")) {
        if (const auto* delta = screen->properties.Find("vertical_scroll_delta")) {
            const double amount = delta->IsBool() ? double(delta->boolean) : delta->NumberOr(padding);
            if (std::isfinite(amount))
                padding = amount;
        }
    }
    const double adjustment = above > below ? -(above + padding) : below + padding;
    const auto offset =
        static_cast<float>(std::clamp(scroll->scroll_offset + adjustment, 0.0, double(scroll->scroll_range)));
    if (offset != scroll->scroll_offset)
        events.push_back(change(*scroll, "#scroll_offset", value(double(offset))));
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
            integer_flag(*screen, "gamepad_cursor_deflection_mode") ||
            (modal && integer_flag(*modal, "modal") && integer_flag(*modal, "gamepad_deflection_mode"));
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

std::vector<input_event> input_router::stick(const frame& scene, float horizontal, float vertical,
                                             unsigned source) {
    if (source != 0 || !std::isfinite(horizontal) || !std::isfinite(vertical) ||
        std::abs(horizontal) <= 0.8f || std::abs(horizontal) <= std::abs(vertical))
        return {};
    const auto* c = lookup(scene, focus_);
    if (!c || !detail::focusable(*c) || !detail::directional_toggling_enabled(*c))
        return {};
    if (auto input = toggle_change(*c, horizontal > 0))
        return {std::move(*input)};
    return {};
}

std::vector<input_event> input_router::activate(const frame& scene) {
    return activate(scene, uses_gamepad(scene.mode) ? input_device::gamepad : input_device::keyboard_mouse);
}

std::vector<input_event> input_router::activate(const frame& scene, input_device device) {
    const auto* c = lookup(scene, focus_);
    if (!c || !detail::focusable(*c))
        return {};
    if (c->type == "selection_wheel") {
        if (c->wheel_slice < 0)
            return {};
        return {wheel_event(*c, input_phase::activate, c->wheel_slice, "select_button_name")};
    }
    auto activated = event(*c, input_phase::activate);
    const bool gamepad = device == input_device::gamepad || device == input_device::gamepad_and_mouse;
    if (const auto* mapping = button_mapping(*c, "button.menu_ok", gamepad, true))
        apply_mapping(activated, *mapping);
    return {std::move(activated)};
}

std::vector<input_event> input_router::enter(const frame& scene) {
    const auto* c = lookup(scene, focus_);
    return c && c->type == "edit_box" ? text(scene, "\n") : activate(scene);
}

std::vector<input_event> input_router::text(const frame& scene, std::string_view text) {
    const auto* c = lookup(scene, focus_);
    if (!c || c->type != "edit_box" || text.empty())
        return {};
    if ((text.starts_with('\n') || text.starts_with('\r')) && !detail::edit_allows_newline(c->properties)) {
        auto result = detail::edit_event(scene, *c, input_phase::text_submit);
        result.text = c->text;
        return {std::move(result)};
    }
    auto result = event(*c, input_phase::text);
    result.text = text;
    return {std::move(result)};
}

std::vector<input_event> input_router::replace_text(const frame& scene, std::string_view text) {
    const auto* c = lookup(scene, focus_);
    if (!c || c->type != "edit_box")
        return {};
    auto result = event(*c, input_phase::text);
    result.text = text;
    result.replace_text = true;
    return {std::move(result)};
}

std::vector<input_event> input_router::backspace(const frame& scene) {
    const auto* c = lookup(scene, focus_);
    if (!c || c->type != "edit_box")
        return {};
    auto result = event(*c, input_phase::text);
    result.erase = true;
    return {std::move(result)};
}

std::vector<input_event> input_router::scroll(const frame& scene, float x, float y, float amount) {
    return scroll(scene, x, y, 0.f, amount);
}

const control* input_router::scroll_target(const frame& scene, float x, float y) const {
    if (!std::isfinite(x) || !std::isfinite(y))
        return nullptr;
    const auto hoverBoundary = hover_.empty() ? no_control : detail::modal_boundary(scene);
    const control* hoveredScroll = nullptr;
    auto first = scene.controls.size();
    for (const auto& entry : hover_) {
        const auto index = detail::find_path(scene, entry.leave.path);
        if (index >= first || !detail::within(scene, index, hoverBoundary))
            continue;
        const auto& hovered = scene.controls[index];
        if (!hovered.enabled || integer_flag(hovered, "always_listen_to_input"))
            continue;
        // The hover pass tests the nearest scroll view at its center.
        const auto* scroll = owner(scene, &hovered, "scroll_view");
        if (scroll && scroll->enabled &&
            accepts_wheel(*scroll, scroll->bounds.x + scroll->bounds.width / 2,
                          scroll->bounds.y + scroll->bounds.height / 2)) {
            hoveredScroll = scroll;
            first = index;
        }
    }
    if (hoveredScroll)
        return hoveredScroll;

    const auto modal = wheel_modal(scene);
    const bool inlineModal = modal != no_control && integer_flag(scene.controls[modal], "inline_modal");
    for (std::size_t i = 0; i < scene.controls.size(); ++i) {
        const auto& node = scene.controls[i];
        if (node.type == "scroll_view" && node.enabled && accepts_wheel(node, x, y) &&
            (inlineModal || modal == no_control || wheel_modal_owner(scene, i) == modal))
            return &node;
    }
    return nullptr;
}

std::vector<input_event> input_router::scroll(const frame& scene, float x, float y, float horizontal,
                                              float vertical) {
    const auto* target = scroll_target(scene, x, y);
    return target ? scroll_displacement(*target, x, y, horizontal, vertical) : std::vector<input_event>{};
}

std::vector<input_event> input_router::wheel(const frame& scene, float x, float y, float horizontal,
                                             float vertical) {
    const auto* target = scroll_target(scene, x, y);
    if (!target)
        return {};
    // The Windows wheel handler keeps its initial vertical multiplier.
    static const float speed = [](const control& first) {
        const auto* configured = first.properties.Find("scroll_speed");
        if (!configured)
            return 1.f;
        if (configured->IsBool())
            return float(configured->boolean);
        return float(configured->NumberOr(1.));
    }(*target);
    return scroll_displacement(*target, x, y, horizontal, -vertical * speed);
}

std::vector<input_event> input_router::reconcile(const frame& scene) {
    std::vector<input_event> result;
    const auto modal = detail::modal_boundary(scene);
    if (!focus_.empty() && !detail::focusable(scene, detail::find_path(scene, focus_), modal))
        result = focus(scene, nullptr);
    std::erase_if(hover_, [&](const auto& target) {
        if (lookup(scene, target.leave.path))
            return false;
        emit_hover(result, target.leave, target.actions);
        return true;
    });
    std::erase_if(previous_presses_, [&](const auto& entry) {
        return !lookup(scene, entry.first);
    });
    for (auto it = captures_.begin(); it != captures_.end();) {
        auto& held = it->second;
        if (!held.event.path.empty() && !lookup(scene, held.event.path)) {
            append(result, cancel((it++)->first));
            continue;
        }
        std::erase_if(held.gestures, [&](const auto& gesture) {
            const auto index = detail::find_path(scene, gesture.path);
            if (index != no_control && scene.controls[index].enabled)
                return false;
            result.push_back({input_phase::scroll_gesture_end, gesture.path, {}, {}, -1, it->first});
            return true;
        });
        if (held.event.path.empty() && held.gestures.empty())
            it = captures_.erase(it);
        else
            ++it;
    }
    return result;
}

}
