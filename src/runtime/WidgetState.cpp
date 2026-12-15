#include "jsonui/detail/WidgetState.hpp"
#include "jsonui/detail/SelectionWheel.hpp"
#include "jsonui/detail/InputNavigation.hpp"

#include <algorithm>
#include <cmath>

namespace jsonui::detail {
namespace {

std::string string_property(const value& props, std::string_view name) {
    if (const auto* entry = props.Find(name))
        return entry->StringOr("");
    return {};
}

bool flag(const value& props, std::string_view name) {
    const auto* entry = props.Find(name);
    return entry && ((entry->IsBool() && entry->BoolOr()) || (entry->IsNumber() && entry->NumberOr() != 0));
}

std::string named_mapping(const control& node, std::string_view action,
                          std::optional<input_mode> mode = std::nullopt, bool focused = false) {
    const auto* mappings = node.properties.Find("button_mappings");
    if (mappings && mappings->IsArray())
        for (const auto& mapping : mappings->ArrayOrEmpty()) {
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

void limit_codepoints(std::string& text, std::size_t maximum) {
    std::size_t count = 0;
    for (std::size_t at = 0; at < text.size(); ++at) {
        if (!continuation(static_cast<unsigned char>(text[at])) && count++ == maximum) {
            text.resize(at);
            break;
        }
    }
}

std::size_t next_offset(const std::string& text, std::size_t at) {
    if (at >= text.size())
        return text.size();
    ++at;
    while (at < text.size() && continuation(static_cast<unsigned char>(text[at])))
        ++at;
    return at;
}

std::size_t previous_offset(const std::string& text, std::size_t at) {
    if (at == 0)
        return 0;
    --at;
    while (at > 0 && continuation(static_cast<unsigned char>(text[at])))
        --at;
    return at;
}

std::size_t count_codepoints(std::string_view text) {
    std::size_t n = 0;
    for (unsigned char c : text)
        n += !continuation(c);
    return n;
}

std::size_t line_start(const std::string& text, std::size_t at) {
    if (at == 0)
        return 0;
    const auto previous = text.rfind('\n', at - 1);
    return previous == std::string::npos ? 0 : previous + 1;
}

std::size_t line_end(const std::string& text, std::size_t at) {
    const auto next = text.find('\n', at);
    return next == std::string::npos ? text.size() : next;
}

char32_t decode(std::string_view piece) {
    const auto b0 = static_cast<unsigned char>(piece[0]);
    if (b0 < 0x80 || piece.size() == 1)
        return b0;
    char32_t c = piece.size() == 2 ? (b0 & 0x1f) : piece.size() == 3 ? (b0 & 0x0f) : (b0 & 0x07);
    for (std::size_t i = 1; i < piece.size(); ++i)
        c = (c << 6) | (static_cast<unsigned char>(piece[i]) & 0x3f);
    return c;
}

// Bedrock text_type filters: ExtendedASCII (default), IdentifierChars, NumberChars.
bool allowed(char32_t cp, std::string_view type, bool newline) {
    if (cp == '\n')
        return newline;
    if (cp < 0x20 || (cp >= 0x7f && cp <= 0x9f))
        return false;
    const bool digit = cp >= U'0' && cp <= U'9';
    if (type == "NumberChars")
        return digit || cp == '.' || cp == '-' || cp == '+';
    if (type == "IdentifierChars")
        return digit || (cp >= U'A' && cp <= U'Z') || (cp >= U'a' && cp <= U'z') || cp == U'_';
    return true;
}

}

const value* widget_state::get(const control& node, std::string_view key) const {
    if (const auto instance = overrides.find(node.path); instance != overrides.end()) {
        if (const auto it = instance->second.find(std::string(key)); it != instance->second.end())
            return &it->second;
    }
    return node.property_bag.Find(key);
}

void widget_state::prune(const key_set& previous, const key_set& live) {
    const auto removed = [&](const std::string& path) {
        return previous.contains(std::string_view(path)) && !live.contains(std::string_view(path));
    };
    std::erase_if(properties, [&](const auto& entry) {
        return removed(entry.first);
    });
    std::erase_if(overrides, [&](const auto& entry) {
        return removed(entry.first);
    });
    std::erase_if(scroll_offsets, [&](const auto& entry) {
        return removed(entry.first);
    });
    std::erase_if(wheel_selections, [&](const auto& entry) { return removed(entry.first); });
    std::erase_if(cycler_pages, [&](const auto& entry) {
        return removed(entry.first);
    });
    std::erase_if(edits, [&](const auto& entry) {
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
        if (control.cycle_pages < 2 || !control.enabled || !within(scene, index, modal))
            continue;
        const auto next = string_property(control.properties, "next_sub_page_button_name");
        const auto previous = string_property(control.properties, "prev_sub_page_button_name");
        auto routed = std::string(action);
        if (routed != next && routed != previous)
            if (const auto* mappings = control.properties.Find("button_mappings"))
                for (const auto& mapping : mappings->ArrayOrEmpty()) {
                    if (string_property(mapping, "from_button_id") != action ||
                        string_property(mapping, "mapping_type") != "global")
                        continue;
                    const auto* ignored = mapping.Find("ignored");
                    if (!ignored || (!ignored->BoolOr() && ignored->NumberOr() == 0)) {
                        routed = string_property(mapping, "to_button_id");
                        break;
                    }
                }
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
    if (overrides.size() < 100000 || overrides.contains(std::string(path)))
        overrides[std::string(path)].insert_or_assign(std::string(key), std::move(data));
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

widget_state::edit_session& widget_state::session(const control& node) {
    auto [it, added] = edits.try_emplace(node.path);
    if (added) {
        if (const auto* current = get(node, "#property_field"); current && current->IsString())
            it->second.text = current->StringOrEmpty();
        else
            it->second.text = node.text;
        it->second.caret = it->second.anchor = it->second.text.size();
    } else if (const auto* current = get(node, "#property_field");
               current && current->IsString() && current->StringOrEmpty() != it->second.text) {
        // The host changed the bound text: adopt it and clamp the caret.
        it->second.text = current->StringOrEmpty();
        it->second.caret = std::min(it->second.caret, it->second.text.size());
        it->second.anchor = std::min(it->second.anchor, it->second.text.size());
    }
    return it->second;
}

void widget_state::project(const control& node, edit_session& state) {
    set(node.path, "#property_field", value(state.text));
    set(node.path, "#edit_text", value(state.text));
    set(node.path, "#edit_caret", value(static_cast<long long>(state.caret)));
    set(node.path, "#edit_anchor", value(static_cast<long long>(state.anchor)));
    set(node.path, "#edit_selected", value(state.selected));
}

std::vector<binding_write> widget_state::apply(const frame& scene, const input_event& event) {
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
    if (node && node->type == "selection_wheel" && event.property == "#hover_slice" &&
        event.data.IsInteger() && (event.phase == input_phase::change || event.phase == input_phase::activate)) {
        const auto slice = static_cast<int>(std::clamp(event.data.IntegerOr(-1), std::int64_t{-1}, std::int64_t{16384}));
        if (slice < wheel_slice_count(node->properties)) {
            wheel_selections.insert_or_assign(node->path, slice);
            set(node->path, "#hover_slice", value(slice));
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
        mark("#hovered", true);
        break;
    case input_phase::hover_leave:
        mark("#hovered", false);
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
            const auto* old = get(*node, "#toggle_state");
            const bool checked = old ? old->BoolOr(false) : flag(node->properties, "toggle_default_state");
            const auto group = string_property(node->properties, "toggle_name");
            if (!group.empty() && flag(node->properties, "radio_toggle_group")) {
                const auto* selected = node->property_bag.Find("#toggle_index");
                if (selected && selected->IsNumber() && std::isfinite(selected->NumberOr()) &&
                    selected->NumberOr() >= 0 && selected->NumberOr() < 1000000)
                    radio_selection[group] = static_cast<int>(selected->NumberOr());
                publish("#toggle_state", value(true));
            } else {
                publish("#toggle_state", value(!checked));
            }
        }
        break;
    case input_phase::change:
        if (!node || !node->enabled)
            break;
        if (event.property == "#scroll_offset" && node->type == "scroll_view" && event.data.IsNumber() &&
            std::isfinite(event.data.NumberOr())) {
            scroll_offsets[node->path] =
                static_cast<float>(std::clamp(event.data.NumberOr(), 0., double(node->scroll_range)));
        } else if (event.property == "#slider_value" && node->type == "slider" && event.data.IsNumber() &&
                   std::isfinite(event.data.NumberOr())) {
            publish(event.property, event.data);
        }
        break;
    case input_phase::scroll:
        if (node && node->enabled && node->type == "scroll_view" && std::isfinite(event.wheel)) {
            const float old =
                scroll_offsets.contains(node->path) ? scroll_offsets[node->path] : node->scroll_offset;
            scroll_offsets[node->path] = std::clamp(old + event.wheel, 0.f, node->scroll_range);
        }
        break;
    case input_phase::select:
    case input_phase::deselect:
        if (node && node->type == "edit_box") {
            auto& state = session(*node);
            state.selected = event.phase == input_phase::select;
            if (state.selected) {
                state.caret = state.anchor = state.text.size();
                state.column.reset();
            }
            project(*node, state);
        } else if (event.phase == input_phase::deselect) {
            if (auto it = edits.find(event.path); it != edits.end()) {
                it->second.selected = false;
                set(event.path, "#edit_selected", value(false));
            }
        }
        break;
    case input_phase::text:
        if (node && node->enabled && node->type == "edit_box") {
            auto& state = session(*node);
            const auto type = string_property(node->properties, "text_type");
            const bool newline = flag(node->properties, "enabled_newline");
            const auto* limit = node->properties.Find("max_length");
            const std::size_t max =
                limit && limit->IsNumber() && std::isfinite(limit->NumberOr()) && limit->NumberOr() >= 0
                    ? static_cast<std::size_t>(std::min(limit->NumberOr(), 65536.))
                    : 65536;
            auto lo = std::min(state.caret, state.anchor), hi = std::max(state.caret, state.anchor);
            bool changed = false;
            const auto replace = [&](std::string_view input) {
                const std::size_t used = count_codepoints(std::string_view(state.text).substr(0, lo)) +
                                         count_codepoints(std::string_view(state.text).substr(hi));
                std::size_t budget = max > used ? max - used : 0;
                std::string accepted;
                for (std::size_t i = 0; i < input.size();) {
                    std::size_t n = 1;
                    const auto b = static_cast<unsigned char>(input[i]);
                    if (b >= 0xf0)
                        n = 4;
                    else if (b >= 0xe0)
                        n = 3;
                    else if (b >= 0xc0)
                        n = 2;
                    n = std::min(n, input.size() - i);
                    auto piece = input.substr(i, n);
                    i += n;
                    if (piece == "\r") {
                        if (i < input.size() && input[i] == '\n')
                            ++i;
                        piece = "\n";
                    }
                    if (!allowed(decode(piece), type, newline) || budget == 0)
                        continue;
                    accepted.append(piece);
                    --budget;
                }
                if (accepted.empty() && lo == hi)
                    return;
                changed = state.text.compare(lo, hi - lo, accepted) != 0 || changed;
                state.text.replace(lo, hi - lo, accepted);
                state.caret = state.anchor = lo + accepted.size();
                state.column.reset();
            };
            const auto pos = state.caret;
            if (event.command < 0 || (!event.text.empty() && event.command < 0)) {
                replace(event.text);
            } else {
                const auto command = static_cast<edit_key>(event.command);
                if (command != edit_key::up && command != edit_key::down)
                    state.column.reset();
                switch (command) {
                case edit_key::backspace:
                case edit_key::erase_forward:
                    if (lo == hi) {
                        if (command == edit_key::erase_forward)
                            hi = next_offset(state.text, hi);
                        else
                            lo = previous_offset(state.text, lo);
                    }
                    changed = lo != hi;
                    state.text.erase(lo, hi - lo);
                    state.caret = state.anchor = lo;
                    break;
                case edit_key::enter:
                    if (newline)
                        replace("\n");
                    break;
                case edit_key::select_all:
                    state.anchor = 0;
                    state.caret = state.text.size();
                    break;
                case edit_key::left:
                    state.caret = !event.extend && lo != hi ? lo : previous_offset(state.text, pos);
                    break;
                case edit_key::right:
                    state.caret = !event.extend && lo != hi ? hi : next_offset(state.text, pos);
                    break;
                case edit_key::home:
                    state.caret = line_start(state.text, pos);
                    break;
                case edit_key::end:
                    state.caret = line_end(state.text, pos);
                    break;
                case edit_key::up:
                case edit_key::down: {
                    const auto start = line_start(state.text, pos), finish = line_end(state.text, pos);
                    if (!state.column)
                        state.column =
                            count_codepoints(std::string_view(state.text).substr(start, pos - start));
                    std::size_t target = start;
                    if (command == edit_key::up) {
                        if (start == 0)
                            break;
                        target = line_start(state.text, start - 1);
                    } else {
                        if (finish == state.text.size())
                            break;
                        target = finish + 1;
                    }
                    const auto stop = line_end(state.text, target);
                    for (std::size_t i = 0; i < *state.column && target < stop; ++i)
                        target = next_offset(state.text, target);
                    state.caret = target;
                    break;
                }
                default:
                    break;
                }
                if (command != edit_key::backspace && command != edit_key::erase_forward &&
                    command != edit_key::enter && command != edit_key::select_all && !event.extend)
                    state.anchor = state.caret;
            }
            if (changed)
                publish("#property_field", value(state.text));
            project(*node, state);
        }
        break;
    }
    return writes;
}

}
