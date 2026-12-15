#include "jsonui/detail/WidgetState.hpp"
#include "jsonui/detail/InputNavigation.hpp"
#include "jsonui/detail/LabelText.hpp"
#include "jsonui/detail/SelectionWheel.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace jsonui::detail {
namespace {

std::string string_property(const value& props, std::string_view name) {
    if (const auto* entry = props.Find(name))
        return entry->StringOr("");
    return {};
}

bool flag(const value& props, std::string_view name) {
    const auto* entry = props.Find(name);
    return entry && ((entry->IsBool() && entry->boolean) || (entry->IsNumber() && entry->number != 0));
}

std::string named_mapping(const control& node, std::string_view action,
                          std::optional<input_mode> mode = std::nullopt, bool focused = false) {
    const auto* mappings = node.properties.Find("button_mappings");
    if (mappings && mappings->IsArray())
        for (const auto& mapping : mappings->array) {
            if (string_property(mapping, "from_button_id") != action || flag(mapping, "ignored"))
                continue;
            const auto type = string_property(mapping, "mapping_type");
            if (mode) {
                const bool gamepad = *mode == input_mode::gamepad || *mode == input_mode::gamepad_and_mouse;
                const auto condition = string_property(mapping, "input_mode_condition");
                if ((condition == "gamepad" && !gamepad) || (condition == "not_gamepad" && gamepad))
                    continue;
            }
            if (type == "global" || (focused && (type == "pressed" || type == "focused")))
                return string_property(mapping, "to_button_id");
        }
    return std::string(action);
}

bool continuation(unsigned char byte) {
    return (byte & 0xc0) == 0x80;
}

void pop_codepoint(std::string& text) {
    if (text.empty())
        return;
    auto at = text.size() - 1;
    while (at > 0 && continuation(static_cast<unsigned char>(text[at])))
        --at;
    text.resize(at);
}

std::size_t prefix_bytes(std::string_view text, std::size_t maximum) {
    std::size_t count = 0;
    for (std::size_t at = 0; at < text.size(); ++at)
        if (!continuation(static_cast<unsigned char>(text[at])) && count++ == maximum)
            return at;
    return text.size();
}

int edit_max_length(const control& node) {
    const auto* limit = node.properties.Find("max_length");
    const auto max = limit ? limit->Integer().value_or(0) : 0;
    return max >= std::numeric_limits<std::int32_t>::min() && max <= std::numeric_limits<std::int32_t>::max()
               ? static_cast<int>(max)
               : 0;
}
}

bool edit_allows_newline(const value& props) {
    const auto* enabled = props.Find("enabled_newline");
    return enabled ? enabled->BoolOr(false) : flag(props, "multiline");
}

bool directional_toggling_enabled(const control& node) {
    const auto* enabled = node.properties.Find("enable_directional_toggling");
    return node.type == "toggle" && enabled && enabled->BoolOr(enabled->Integer().value_or(0) != 0);
}

std::optional<bool> directional_toggle_target(const control& node, std::string_view action) {
    if (node.type != "toggle" || action.empty())
        return std::nullopt;
    if (action == string_property(node.properties, "toggle_on_button"))
        return true;
    if (action == string_property(node.properties, "toggle_off_button"))
        return false;
    return std::nullopt;
}

input_event edit_event(const frame& scene, const control& node, input_phase phase) {
    input_event result{phase, node.path, string_property(node.properties, "text_box_name")};
    const auto collection = string_property(node.properties, "text_edit_box_grid_collection_name");
    if (collection.empty())
        return result;
    for (auto index = find_path(scene, node.path); index != no_control; index = parent_of(scene, index)) {
        const auto& candidate = scene.controls[index];
        if (candidate.collection == collection && candidate.index >= 0) {
            result.collection = collection;
            result.index = candidate.index;
            break;
        }
    }
    return result;
}

const control* edit_label(const frame& scene, std::size_t index) {
    const auto name = string_property(scene.controls[index].properties, "text_control");
    if (name.empty())
        return nullptr;
    for (auto i = index + 1; i < scene.controls.size() && within(scene, i, index); ++i) {
        const auto& child = scene.controls[i];
        if (child.id == name && child.type == "label")
            return &child;
    }
    return nullptr;
}

bool fits_edit_rect(const control* label, const std::string& text, const engine::UiServices& services) {
    if (!label)
        return false;
    const auto font = label->font;
    const float scale = engine::LabelFontScale(label->properties);
    const float width = std::trunc(label->bounds.width);
    const auto measure = [&](const std::string& line) {
        return services.textWidth ? services.textWidth(line, scale, font)
                                  : 6.0f * static_cast<float>(line.size()) * scale;
    };
    if (measure(" ") > width)
        return true;
    const auto lines = engine::WrapLabelText(text, width, measure, true).size();
    const float height =
        services.lineHeight ? services.lineHeight(scale, font) : engine::DefaultLineHeight(font) * scale;
    return std::trunc(height * static_cast<float>(lines)) <= label->bounds.height;
}

const value* widget_state::get(const control& node, std::string_view key) const {
    if (const auto instance = overrides.find(node.path); instance != overrides.end()) {
        if (const auto it = instance->second.find(std::string(key)); it != instance->second.end())
            return &it->second;
    }
    return node.property_bag.Find(key);
}

void widget_state::prune(const std::unordered_set<std::string>& previous,
                         const std::unordered_set<std::string>& live) {
    const auto removed = [&](const std::string& path) {
        return previous.contains(path) && !live.contains(path);
    };
    std::erase_if(properties, [&](const auto& entry) {
        return removed(entry.first);
    });
    std::erase_if(overrides, [&](const auto& entry) {
        return removed(entry.first);
    });
    std::erase_if(scroll_states, [&](const auto& entry) {
        return removed(entry.first);
    });
    std::erase_if(scroll_gestures, [&](const auto& entry) {
        return removed(entry.first);
    });
    std::erase_if(cycler_pages, [&](const auto& entry) {
        return removed(entry.first);
    });
    std::erase_if(wheel_selections, [&](const auto& entry) {
        return removed(entry.first);
    });
    std::erase_if(pressed, [&](const auto& entry) {
        return removed(entry.second);
    });
    std::erase_if(local_writes, [&](const auto& entry) {
        return removed(entry.second.path);
    });
}

void widget_state::cycle(const frame& scene, std::string_view action) {
    if (action.empty())
        return;
    const auto modal = modal_boundary(scene);
    for (std::size_t index = 0; index < scene.controls.size(); ++index) {
        const auto& control = scene.controls[index];
        if ((control.type != "label_cycler" && control.type != "image_cycler") || !control.enabled ||
            control.cycle_pages < 2 || !within(scene, index, modal))
            continue;
        const auto next = string_property(control.properties, "next_sub_page_button_name");
        const auto previous = string_property(control.properties, "prev_sub_page_button_name");
        const auto routed =
            action == next || action == previous ? std::string(action) : named_mapping(control, action);
        if (routed.empty() || (routed != next && routed != previous))
            continue;
        auto& current = cycler_pages.try_emplace(control.path, control.cycle_page).first->second;
        const auto page = current % control.cycle_pages;
        current = routed == next ? (page + 1) % control.cycle_pages
                                 : (page == 0 ? control.cycle_pages - 1 : page - 1);
    }
}

std::vector<std::string> widget_state::wheel_action(const frame& scene, std::string_view action,
                                                    input_mode mode) {
    std::vector<std::string> emitted;
    const bool iterate = wheel_supports_iteration(mode);
    if (action.empty() || (!iterate && mode != input_mode::gamepad))
        return emitted;
    const auto modal = modal_boundary(scene);
    for (std::size_t i = 0; i < scene.controls.size(); ++i) {
        const auto& node = scene.controls[i];
        if (node.type != "selection_wheel" || !node.enabled || !within(scene, i, modal))
            continue;
        const auto count = wheel_slice_count(node.properties);
        const auto selection = wheel_selections.find(node.path);
        const auto current = selection == wheel_selections.end() || selection->second >= count
                                 ? node.wheel_slice
                                 : selection->second;
        const auto left = string_property(node.properties, "iterate_left_button_name");
        const auto right = string_property(node.properties, "iterate_right_button_name");
        const auto input = properties.find(node.path);
        const bool focused = input != properties.end() && input->second.contains("#focused");
        const auto routed = action == left || action == right ? std::string(action)
                                                              : named_mapping(node, action, mode, focused);
        if (routed.empty())
            continue;
        int next = current;
        const char* response = "hover_button_name";
        if (iterate && (routed == left || routed == right)) {
            next = wheel_step(current, count, routed == right);
            if (next == current)
                continue;
        } else {
            constexpr std::string_view prefix = "button.select_";
            if (!routed.starts_with(prefix))
                continue;
            const auto name = std::string_view(routed).substr(prefix.size());
            const auto state = std::find(node.wheel_states.rbegin(), node.wheel_states.rend(), name);
            if (state == node.wheel_states.rend())
                continue;
            if (mode != input_mode::gamepad || current < 0)
                next = static_cast<int>(state.base() - node.wheel_states.begin()) - 2;
            if (next >= count)
                continue;
            response = "select_button_name";
        }
        wheel_selections.insert_or_assign(node.path, next);
        if (auto name = string_property(node.properties, response); !name.empty())
            emitted.push_back(std::move(name));
    }
    return emitted;
}

void widget_state::set(std::string_view path, std::string_view key, value data) {
    if (path.empty() || !key.starts_with('#'))
        return;
    const std::string instance(path);
    if (overrides.size() < 100000 || overrides.contains(instance)) {
        if (key == "#force_scroll_to_end") {
            if (const auto it = scroll_states.find(instance); it != scroll_states.end())
                it->second.forceRequested = false;
        }
        overrides[instance].insert_or_assign(std::string(key), std::move(data));
    }
}

void widget_state::commit_scroll(const std::string& path, const engine::ScrollState& state) {
    auto& scroll = scroll_states.insert_or_assign(path, state).first->second;
    if (!state.elastic && state.offset)
        reset_scroll_motion(path, scroll, *state.offset);
    if (!state.forceRequested)
        return;
    const auto found = overrides.find(path);
    if (found == overrides.end())
        return;
    if (const auto force = found->second.find("#force_scroll_to_end");
        force != found->second.end() && force->second.BoolOr(false))
        found->second.erase(force);
    if (found->second.empty())
        overrides.erase(found);
}

widget_state::ScrollGesture* widget_state::reset_scroll_motion(const std::string& path,
                                                               engine::ScrollState& scroll, float offset) {
    const auto it = scroll_gestures.find(path);
    scroll.offset = offset;
    scroll.elastic = it != scroll_gestures.end();
    if (!scroll.elastic)
        return nullptr;
    it->second.target = offset;
    it->second.velocity = 0.f;
    return &it->second;
}

void widget_state::ScrollGesture::advance(float& offset, float range, float overscroll, float dt) {
    constexpr float samplePeriod = .05f;
    const float elapsed = sampleTime + dt;
    const float distance = std::exchange(pending, 0.f);
    if (dt >= samplePeriod) {
        previousSample = currentSample;
        currentSample = distance;
        sampleTime = samplePeriod;
    } else if (elapsed <= samplePeriod) {
        sample += distance;
        sampleTime = elapsed;
    } else {
        const float remaining = samplePeriod - sampleTime;
        const float fraction = remaining / samplePeriod;
        sampleTime = dt - remaining;
        const float completed = sample + distance * fraction;
        sample = distance * (1.f - fraction);
        previousSample = currentSample;
        currentSample = completed;
    }

    const float fraction = sampleTime / samplePeriod;
    float targetVelocity = (previousSample * (1.f - fraction) + currentSample * fraction) / samplePeriod;
    target += dt * targetVelocity;
    if (release) {
        const float lastVelocity = currentSample / samplePeriod;
        if (lastVelocity >= 0 ? lastVelocity > targetVelocity : lastVelocity < targetVelocity)
            targetVelocity = lastVelocity;
        velocity = targetVelocity;
        sample = sampleTime = previousSample = currentSample = 0;
        release = false;
    }
    for (float left = dt; left > 0.f; left -= .01f) {
        const float step = std::min(left, .01f);
        const float edge = std::clamp(offset, 0.f, range);
        float acceleration = edge == offset
                                 ? -std::copysign(std::min(200.f, std::abs(velocity) / step), velocity)
                                 : (edge - offset) * 300.f - velocity * 34.641018f;
        if (held)
            acceleration =
                acceleration + (target - offset) * 1000.f + (targetVelocity - velocity) * 63.245552f;
        const float nextVelocity = velocity + acceleration * step;
        const float next = offset + nextVelocity * step;
        offset = std::clamp(next, -overscroll, range + overscroll);
        velocity = std::clamp(nextVelocity, -2000.f, 2000.f);
        if ((next < offset && velocity < 0.f) || (next > offset && velocity > 0.f))
            velocity = 0.f;
    }
    if (!held)
        target = offset;
}

bool widget_state::update_scroll(const frame& scene, double dt) {
    const float elapsed = static_cast<float>(std::min(dt, .25));
    if (elapsed <= 0)
        return false;
    bool changed = !scroll_gestures.empty();
    const float fadeStep = static_cast<float>(std::min(dt, 1.));
    for (auto& [path, scroll] : scroll_states) {
        if (!scroll.thumbFade || !scroll.thumbFade->active())
            continue;
        const auto gesture = scroll_gestures.find(path);
        if (gesture != scroll_gestures.end() && std::abs(gesture->second.velocity) > 1.f)
            continue;
        scroll.thumbFade->alpha = std::max(0.f, scroll.thumbFade->alpha - fadeStep);
        changed = true;
    }
    for (auto it = scroll_gestures.begin(); it != scroll_gestures.end();) {
        auto& scroll = scroll_states.at(it->first);
        auto& gesture = it->second;
        const auto index = find_path(scene, it->first);
        if (index == no_control || !scene.controls[index].enabled || !scene.controls[index].scroll_gesture) {
            scroll.elastic = false;
            it = scroll_gestures.erase(it);
            continue;
        }
        const auto& node = scene.controls[index];
        float offset = scroll.offset.value_or(node.scroll_offset);
        gesture.advance(offset, node.scroll_range, node.scroll_viewport_length * .25f, elapsed);
        const float edge = std::clamp(offset, 0.f, node.scroll_range);
        const bool finished =
            !gesture.held && std::abs(gesture.velocity) < .05f && std::abs(offset - edge) < .001f;
        scroll.elastic = !finished;
        scroll.offset = finished ? edge : offset;
        if (finished)
            it = scroll_gestures.erase(it);
        else
            ++it;
    }
    return changed;
}

bool widget_state::scrolling() const {
    return !scroll_gestures.empty() || std::ranges::any_of(scroll_states, [](const auto& entry) {
        const auto& fade = entry.second.thumbFade;
        return fade && fade->active();
    });
}

std::optional<binding_write> widget_state::write(const control& node, std::string_view key, value data) {
    set(node.path, key, data);

    for (const auto& spec : node.binding_specs) {
        const auto name = string_property(spec, "binding_name");
        auto target = string_property(spec, "binding_name_override");
        if (target.empty())
            target = name;
        if (target != key || !name.starts_with('#') || name.find_first_of(" ()\t") != std::string::npos)
            continue;
        const auto kind = string_property(spec, "binding_type");
        if (kind != "" && kind != "global" && kind != "collection")
            continue;
        auto collection = kind == "collection" ? string_property(spec, "binding_collection_name") : "";
        if (kind == "collection" && (collection.empty() || collection != node.collection || node.index < 0))
            continue;
        binding_write result{name, collection, node.path, node.index, std::move(data)};

        local_writes.insert_or_assign(node.path + "\n" + std::string(key), result);
        return result;
    }
    return std::nullopt;
}

std::vector<std::string> widget_state::external_write(std::string_view name, std::string_view collection) {
    std::vector<std::string> changed;
    for (auto it = local_writes.begin(); it != local_writes.end();) {
        const auto& binding = it->second;
        if (binding.collection != collection || (!name.empty() && binding.name != name)) {
            ++it;
            continue;
        }
        const auto key = it->first.substr(binding.path.size() + 1);
        if (auto values = overrides.find(binding.path); values != overrides.end()) {
            values->second.erase(key);
            if (values->second.empty())
                overrides.erase(values);
        }
        changed.push_back(binding.path);
        it = local_writes.erase(it);
    }
    return changed;
}

std::vector<binding_write> widget_state::apply(const frame& scene, const input_event& event,
                                               const engine::UiServices& services,
                                               std::vector<input_event>* notifications) {
    std::vector<binding_write> writes;
    const auto index = find_path(scene, event.path);
    const auto* node = index == no_control ? nullptr : &scene.controls[index];
    const auto mark = [&](std::string_view key, bool enabled) {
        if (event.path.empty())
            return;
        if (enabled) {
            if (properties.size() < 100000 || properties.contains(event.path))
                properties[event.path].insert_or_assign(std::string(key), value(true));
        } else if (auto it = properties.find(event.path); it != properties.end()) {
            it->second.erase(std::string(key));
            if (it->second.empty())
                properties.erase(it);
        }
    };
    const auto publish = [&](std::string_view key, value data) {
        if (node) {
            if (auto binding = write(*node, key, std::move(data)))
                writes.push_back(std::move(*binding));
        }
    };
    const auto toggleChecked = [&] {
        const auto* old = get(*node, "#toggle_state");
        return old ? old->BoolOr(false) : flag(node->properties, "toggle_default_state");
    };
    const auto setToggle = [&](bool checked) {
        if (flag(node->properties, "radio_toggle_group")) {
            const auto group = string_property(node->properties, "toggle_name");
            checked = node->type == "toggle" || !group.empty() || checked;
            const auto* selected = node->property_bag.Find("#toggle_index");
            if (!group.empty() && selected && selected->IsNumber() && std::isfinite(selected->number) &&
                selected->number >= 0 && selected->number < 1000000)
                radio_selection[group] = static_cast<int>(selected->number);
        }
        publish("#toggle_state", value(checked));
    };
    const auto setScrollOffset = [&](engine::ScrollState& scroll, double requested) {
        const auto offset = static_cast<float>(std::clamp(requested, 0., double(node->scroll_range)));
        if (auto* gesture = reset_scroll_motion(node->path, scroll, offset))
            gesture->advance(*scroll.offset, node->scroll_range, node->scroll_viewport_length * .25f, 0.f);
        if (!node->scroll_horizontal && std::abs(offset - node->scroll_range) < .1f)
            scroll.bottomRequested = true;
    };
    if (node && node->type == "edit_box") {
        const auto state = properties.find(node->path);
        const bool selected = state != properties.end() && state->second.contains("#text_edit_selected");
        const auto* deselect = node->properties.Find("can_be_deselected");
        const bool canDeselect = !deselect || deselect->BoolOr(true);
        const bool interaction = event.interacted && node->enabled;
        const bool select = !selected && interaction && event.handle_select;
        const bool deselectSelected =
            selected && canDeselect &&
            (event.phase == input_phase::blur ||
             (interaction && event.handle_deselect &&
              !(event.handle_select && event.source_button == "button.menu_select")));
        if (select || deselectSelected) {
            mark("#text_edit_selected", select);
            if (notifications) {
                auto notification = edit_event(scene, *node, input_phase::text_selection);
                notification.property = "#text_edit_selected";
                notification.data = value(select);
                notifications->push_back(std::move(notification));
            }
        }
    }
    switch (event.phase) {
    case input_phase::focus:
        mark("#focused", true);
        break;
    case input_phase::blur:
        mark("#focused", false);
        break;
    case input_phase::hover_enter:
        if (node && node->enabled && node->type == "toggle") {
            const auto* onHover = get(*node, "#toggle_on_hover");
            const auto state = properties.find(node->path);
            if (onHover && onHover->BoolOr(false) &&
                (state == properties.end() || !state->second.contains("#hovered")))
                setToggle(!toggleChecked());
        }
        mark("#hovered", true);
        break;
    case input_phase::hover_leave:
        mark("#hovered", false);
        if (node && node->type == "selection_wheel")
            wheel_selections.insert_or_assign(node->path, -1);
        break;
    case input_phase::press:
        if (node && node->enabled) {
            pressed[event.pointer] = event.path;
            mark("#pressed", true);
        }
        break;
    case input_phase::release:
    case input_phase::cancel:
        pressed.erase(event.pointer);
        if (std::ranges::none_of(pressed, [&](const auto& p) {
                return p.second == event.path;
            }))
            mark("#pressed", false);
        break;
    case input_phase::activate:
        if (node && node->enabled && (node->type == "toggle" || node->type == "dropdown")) {
            const bool checked = toggleChecked();
            const auto target = directional_toggle_target(*node, event.action);
            if (!target)
                setToggle(!checked);
            else if (directional_toggling_enabled(*node) && checked != *target)
                setToggle(*target);
        }
        if (node && node->enabled && node->type == "selection_wheel" && event.property == "#hover_slice") {
            const auto slice = event.data.Integer().value_or(-1);
            if (slice >= 0 && slice < wheel_slice_count(node->properties))
                wheel_selections.insert_or_assign(node->path, static_cast<int>(slice));
        }
        break;
    case input_phase::change:
        if (!node || !node->enabled)
            break;
        if (event.property == "#toggle_state" && node->type == "toggle" && event.data.IsBool()) {
            setToggle(event.data.boolean);
        } else if (event.property == "#scroll_offset" && node->type == "scroll_view" &&
                   event.data.IsNumber() && std::isfinite(event.data.number)) {
            setScrollOffset(scroll_states[node->path], event.data.number);
        } else if (event.property == "#slider_value" && node->type == "slider" && event.data.IsNumber() &&
                   std::isfinite(event.data.number)) {
            publish(event.property, event.data);
        } else if (event.property == "#hover_slice" && node->type == "selection_wheel") {
            const auto slice = event.data.Integer().value_or(-2);
            if (slice >= -1 && slice < wheel_slice_count(node->properties))
                wheel_selections.insert_or_assign(node->path, static_cast<int>(slice));
        }
        break;
    case input_phase::scroll:
        if (node && node->enabled && node->type == "scroll_view" && std::isfinite(event.wheel)) {
            auto& scroll = scroll_states[node->path];
            setScrollOffset(scroll, double(scroll.offset.value_or(node->scroll_offset)) + event.wheel);
        }
        break;
    case input_phase::scroll_gesture_begin:
        if (node && node->enabled && (node->scroll_gesture || node->touch_scrollbar)) {
            auto& scroll = scroll_states[node->path];
            if (node->touch_scrollbar)
                scroll.thumbFade = engine::ScrollState::ThumbFade{event.pointer, 1.f, *node->touch_scrollbar};
            if (node->scroll_gesture) {
                auto [it, inserted] = scroll_gestures.try_emplace(node->path);
                auto& gesture = it->second;
                if (inserted || !gesture.held) {
                    const float target =
                        inserted ? scroll.offset.value_or(node->scroll_offset) : gesture.target;
                    gesture = ScrollGesture{event.pointer, true, gesture.release, gesture.velocity, target};
                }
                scroll.elastic = true;
            }
        }
        break;
    case input_phase::scroll_gesture_move:
    case input_phase::scroll_gesture_end:
        if (event.phase == input_phase::scroll_gesture_end) {
            if (const auto scroll = scroll_states.find(event.path); scroll != scroll_states.end()) {
                auto& fade = scroll->second.thumbFade;
                if (fade && fade->pointer == event.pointer)
                    fade->pointer.reset();
            }
        }
        if (const auto it = scroll_gestures.find(event.path);
            it != scroll_gestures.end() && it->second.held && it->second.pointer == event.pointer) {
            auto& gesture = it->second;
            if (event.phase == input_phase::scroll_gesture_end) {
                gesture.held = false;
                gesture.release = true;
            } else if (node && node->scroll_gesture_motion && std::isfinite(gesture.pending + event.wheel)) {
                gesture.pending += event.wheel;
            }
        }
        break;
    case input_phase::text:
        if (node && node->enabled && node->type == "edit_box") {
            const auto* label = edit_label(scene, index);
            const auto* current = get(*node, "#property_field");
            const bool writeLabel = !current && label && !label->text_binding.empty();
            if (writeLabel)
                current = get(*label, label->text_binding);
            auto text = current ? current->StringOr("") : node->text;
            const auto max = edit_max_length(*node);
            const bool constrain = flag(node->properties, "constrain_to_rect");
            if (event.replace_text) {
                text.assign(event.text, 0,
                            prefix_bytes(event.text, static_cast<std::size_t>(std::max(0, max))));
                while (constrain && !text.empty() && !fits_edit_rect(label, text, services))
                    pop_codepoint(text);
            } else if (event.erase || event.text.starts_with('\b')) {
                if (text.empty())
                    break;
                pop_codepoint(text);
            } else {
                const bool newline = event.text.starts_with('\n') || event.text.starts_with('\r');
                if (event.text.empty() || (newline && !edit_allows_newline(node->properties)) || max < 0)
                    break;
                text += event.text;
                if (prefix_bytes(text, static_cast<std::size_t>(max)) < text.size() ||
                    (constrain && !fits_edit_rect(label, text, services)))
                    break;
            }
            if (writeLabel) {
                if (auto binding = write(*label, label->text_binding, value(std::move(text))))
                    writes.push_back(std::move(*binding));
            } else {
                publish("#property_field", value(std::move(text)));
            }
        }
        break;
    case input_phase::text_submit:
    case input_phase::text_selection:
        break;
    }
    return writes;
}
}
