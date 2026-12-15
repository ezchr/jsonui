#include "jsonui/detail/InputNavigation.hpp"
#include "jsonui/detail/UiColor.hpp"
#include "jsonui/detail/WidgetState.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <jsonui/jsonui.hpp>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace jsonui {
namespace {
using library = engine::UiLibrary;

void resolve_render_colors(control& node) {
    auto* color = node.properties.Find("color");
    auto* locked = node.type == "label" ? node.properties.Find("locked_color") : nullptr;
    if (!color && !locked)
        return;
    const auto& white = engine::WhiteUiColor();
    if (color)
        *color = engine::ReadUiColor(*color, white, true);
    if (locked)
        *locked = engine::ReadUiColor(*locked, color ? *color : white, true);
}

bool equal(const value& a, const value& b) {
    if (a.type != b.type)
        return false;
    switch (a.type) {
    case value::Type::Null:
        return true;
    case value::Type::Bool:
        return a.boolean == b.boolean;
    case value::Type::Number:
        return a.number == b.number && a.Integer() == b.Integer() &&
               a.UnsignedInteger() == b.UnsignedInteger();
    case value::Type::String:
        return a.string == b.string && a.IsLiteralString() == b.IsLiteralString();
    case value::Type::Array:
        return a.array.size() == b.array.size() &&
               std::equal(a.array.begin(), a.array.end(), b.array.begin(), equal);
    case value::Type::Object:
        return a.object.size() == b.object.size() &&
               std::equal(a.object.begin(), a.object.end(), b.object.begin(),
                          [](const auto& x, const auto& y) {
                              return x.first == y.first && equal(x.second, y.second);
                          });
    }
    return false;
}

bool assign(bindings& map, std::string_view key, value v) {
    auto it = map.find(std::string(key));
    if (it != map.end()) {
        if (equal(it->second, v))
            return false;
        it->second = std::move(v);
    } else
        map.emplace(key, std::move(v));
    return true;
}

rect intersect(rect a, rect b) {
    auto x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    return {x, y, std::max(0.f, std::min(a.x + a.width, b.x + b.width) - x),
            std::max(0.f, std::min(a.y + a.height, b.y + b.height) - y)};
}

bool mask_intersects_bounds(rect mask, rect bounds) {
    if (mask.width * mask.height < std::numeric_limits<float>::epsilon())
        return true;
    const auto contains = [](rect r, float x, float y) {
        return x >= r.x && x <= r.x + r.width && y >= r.y && y <= r.y + r.height;
    };
    const float right = bounds.x + bounds.width, bottom = bounds.y + bounds.height;
    return contains(mask, bounds.x, bounds.y) || contains(mask, right, bounds.y) ||
           contains(mask, bounds.x, bottom) || contains(mask, right, bottom) ||
           contains(bounds, mask.x + mask.width * .5f, mask.y + mask.height * .5f);
}

bool outside_mask_for_batch(rect mask, rect bounds) {
    const float width = std::round(mask.width), height = std::round(mask.height);
    if (width == 0.f || height == 0.f)
        return false;
    const float left = std::round(mask.x), top = std::round(mask.y);
    const float x = std::round(bounds.x), y = std::round(bounds.y);
    return x > left + width || y > top + height || left > x + std::round(bounds.width) ||
           top > y + std::round(bounds.height);
}

bool clip_flag(const engine::LNode& node, const char* property, bool fallback) {
    const auto* value = node.Get(property);
    if (!value)
        return fallback;
    if (const auto integer = value->Integer())
        return *integer != 0;
    return value->BoolOr(fallback);
}

struct clip_event_state {
    std::unordered_set<std::string> clipped_controls;
    clip_notifications notifications;

    void update(const engine::LNode& n, bool outside) {
        const auto* name = n.Get("clip_state_change_event");
        if (!name || !name->IsString())
            return;
        const bool changed = outside ? clipped_controls.insert(n.instanceKey).second
                                     : clipped_controls.erase(n.instanceKey) != 0;
        if (!changed)
            return;
        constexpr std::size_t max_pending = 4096;
        if (notifications.events.size() < max_pending)
            notifications.events.push_back({name->string, n.instanceKey, n.collection, n.index, outside});
        else
            ++notifications.dropped;
    }
};

void emit(frame& out, const engine::LNode& n, clip_event_state& clip_events, std::optional<rect> mask = {},
          bool clipping = true, bool draw_subtree = true, std::size_t parent = no_control) {
    if (!n.visible || !n.paint)
        return;
    const rect bounds{n.ax, n.ay, n.w, n.h};
    const auto viewport = rect{0, 0, out.viewport.width, out.viewport.height};
    clipping = clip_flag(n, "allow_clipping", clipping);
    if (clip_flag(n, "clips_children", false)) {
        const float width = std::max(0.f, bounds.width), height = std::max(0.f, bounds.height);
        if (mask && draw_subtree)
            draw_subtree = mask_intersects_bounds(*mask, {bounds.x, bounds.y, width, height});
        float x = 0, y = 0;
        if (const auto* offset = n.Get("clip_offset"); offset && offset->IsArray()) {
            const auto component = [&](std::size_t axis) {
                if (axis >= offset->array.size())
                    return 0.f;
                const auto& value = offset->array[axis];
                const float inset = value.IsBool() ? static_cast<float>(value.boolean)
                                                   : static_cast<float>(value.NumberOr(0));
                return std::isfinite(inset) ? inset : 0.f;
            };
            x = component(0);
            y = component(1);
        }
        const rect inset{bounds.x + x, bounds.y + y, width - 2 * x, height - 2 * y};
        if (mask) {
            mask = intersect(*mask, inset);
        } else {
            const float left = std::max(0.f, inset.x), top = std::max(0.f, inset.y);
            mask = {left, top, std::max(0.f, inset.x + inset.width - left),
                    std::max(0.f, inset.y + inset.height - top)};
        }
    }
    const auto clip = clipping && mask ? intersect(viewport, *mask) : viewport;
    const auto index = out.controls.size();
    out.controls.push_back({n.id, n.instanceKey, n.type, n.collection, n.index, n.layer, bounds, clip,
                            n.alpha, n.enabled, n.text, n.p, n.bag, n.lines, parent, n.scrollOffset,
                            n.scrollRange});
    auto& control = out.controls.back();
    if (n.IsImage() || n.IsLabel())
        resolve_render_colors(control);
    control.font = n.font;
    control.scroll_content = n.scrollContent;
    control.scroll_horizontal = n.scrollHorizontal;
    control.scroll_viewport_length = n.scrollViewportLength;
    control.scroll_gesture = n.scrollGesture;
    control.scroll_gesture_motion = n.scrollGestureMotion;
    control.touch_scrollbar = n.touchScrollbar;
    if (n.type == "scroll_view") {
        const auto bounds_of = [](const engine::LNode* node) -> std::optional<rect> {
            if (!node)
                return {};
            return rect{node->ax, node->ay, node->w, node->h};
        };
        control.scroll_wheel = scroll_wheel_regions{bounds_of(n.wheelViewport), bounds_of(n.wheelTrack)};
    }
    control.slider_start = n.sliderStart;
    control.slider_end = n.sliderEnd;
    control.slider_thumb = {n.sliderThumb[0], n.sliderThumb[1], n.sliderThumb[2], n.sliderThumb[3]};
    control.slider_vertical = n.sliderVertical;
    control.slider_progress_ratio = n.sliderProgressRatio;
    control.nine_slice_override = n.nineSliceOverride;
    control.scroll_track = {n.scrollTrackX, n.scrollTrackTop, n.scrollTrackWidth, n.scrollTrackHeight};
    control.scroll_max = n.scrollMax;
    control.cycle_page = n.cyclePage;
    control.cycle_pages = n.cyclePages;
    control.wheel_slice = n.wheelSlice;
    control.wheel_states = n.wheelStates;
    if (n.type == "slider" || n.type == "toggle" || n.type == "edit_box" || n.type == "dropdown")
        control.binding_specs = n.src->bindings;
    if (n.editableText) {
        const auto* source = n.src->props.Find("text");
        if (source && source->IsString() && source->string.starts_with('#')) {
            control.text_binding = source->string;
            control.binding_specs = n.src->bindings;
        }
    }
    if (draw_subtree) {
        const bool outside = clipping && mask && outside_mask_for_batch(*mask, bounds);
        if (clipping || n.IsImage() || n.IsLabel() || n.type == "custom")
            clip_events.update(n, outside);
        if (!outside) {
            if (n.IsImage())
                out.draws.push_back({command_kind::image, index});
            else if (n.IsLabel())
                out.draws.push_back({command_kind::label, index});
            else if (n.type == "custom")
                out.draws.push_back({command_kind::custom, index});
        }
    }
    for (auto& kid : n.kids)
        emit(out, *kid, clip_events, mask, clipping, draw_subtree, index);
}

struct data_source final : engine::UiData {
    bindings global;
    std::unordered_map<std::string, std::vector<bindings>> collections;
    std::unordered_map<std::string, std::vector<std::string>> collectionIdentities;
    std::unordered_map<std::string, std::vector<factory_item>> factories;

    bool Global(const std::string& key, value& out) const override {
        auto it = global.find(key);
        if (it == global.end())
            return false;
        out = it->second;
        return true;
    }

    int CollectionSize(const std::string& name) const override {
        auto it = collections.find(name);
        return it == collections.end() ? 0 : static_cast<int>(std::min<size_t>(16384, it->second.size()));
    }

    std::string CollectionIdentity(const std::string& name, int i) const override {
        const auto it = collectionIdentities.find(name);
        if (it == collectionIdentities.end() || i < 0 || static_cast<size_t>(i) >= it->second.size())
            return {};
        return it->second[static_cast<size_t>(i)];
    }

    bool CollectionValue(const std::string& name, int i, const std::string& key, value& out) const override {
        auto it = collections.find(name);
        if (it == collections.end() || i < 0 || static_cast<size_t>(i) >= it->second.size())
            return false;
        auto v = it->second[i].find(key);
        if (v == it->second[i].end())
            return false;
        out = v->second;
        return true;
    }

    std::vector<factory_item> Factory(const std::string& name) const override {
        auto it = factories.find(name);
        return it == factories.end() ? std::vector<factory_item>{} : it->second;
    }
};
}

struct context::impl {
    std::shared_ptr<library> lib;
    std::vector<std::filesystem::path> roots;
    texture_mounts texture_roots;
    std::vector<std::string> problems;
    bool packs = true;
    std::shared_ptr<assets> resources;
};

struct screen::impl {
    std::shared_ptr<library> lib;
    std::string reference;
    bindings variables;
    engine::ScreenEnvironment environment;
    data_source data;
    services svc;
    std::shared_ptr<assets> resources;
    engine::AnimHost anim;
    detail::widget_state widgets;
    clip_event_state clip_events;
    build_report report;
    std::unordered_set<std::string> invalidStaticControls;
    std::unique_ptr<engine::Node> tree;
    frame output;
    bool dirty = true, compile_dirty = true;
    size_t evaluations = 0, compilations = 0;

    value animation(std::string ref, const std::string& current_ns) {
        if (ref.starts_with('@'))
            ref.erase(0, 1);
        auto dot = ref.find('.');
        auto ns = dot == std::string::npos ? current_ns : ref.substr(0, dot);
        auto name = dot == std::string::npos ? ref : ref.substr(dot + 1);
        if (const auto* def = lib->Find(ns, name))
            return *def->json;
        return {};
    }
};

context::context() : p(std::make_unique<impl>()) {
}

context::~context() = default;
context::context(context&&) noexcept = default;
context& context::operator=(context&&) noexcept = default;

bool context::load(std::vector<std::filesystem::path> roots, bool packs, texture_mounts texture_roots) {
    auto candidate = std::make_shared<library>();
    std::vector<std::string> paths;
    paths.reserve(roots.size());
    for (auto& path : roots)
        paths.push_back(path.string());
    if (packs)
        candidate->SetPackRoots(std::move(paths));
    else
        candidate->SetRoots(std::move(paths));
    const bool scanned = candidate->Scan();
    candidate->GlobalVariables();
    p->problems = candidate->Problems();

    if (!scanned)
        return false;
    p->resources =
        std::make_shared<assets>(packs ? roots : std::vector<std::filesystem::path>{}, texture_roots);
    p->resources->load_language("en_US");
    p->lib = std::move(candidate);
    p->roots = std::move(roots);
    p->texture_roots = std::move(texture_roots);
    p->packs = packs;
    return true;
}

bool context::load_packs(std::vector<std::filesystem::path> roots) {
    return load_packs(std::move(roots), {});
}

bool context::load_packs(std::vector<std::filesystem::path> roots, texture_mounts texture_roots) {
    return load(std::move(roots), true, std::move(texture_roots));
}

bool context::load_ui_directories(std::vector<std::filesystem::path> roots) {
    return load(std::move(roots), false, {});
}

bool context::reload() {
    return load(p->roots, p->packs, p->texture_roots);
}

bool context::changed() const {
    return p->lib && p->lib->Changed();
}

const std::vector<std::string>& context::diagnostics() const {
    return p->problems;
}

std::vector<std::string> context::definitions() {
    return p->lib ? p->lib->References() : std::vector<std::string>{};
}

value context::definition_document(std::string_view reference) {
    const auto dot = reference.find('.');
    if (!p->lib || dot == std::string_view::npos)
        throw std::invalid_argument("jsonui: unknown control " + std::string(reference));
    const auto* def =
        p->lib->Find(std::string(reference.substr(0, dot)), std::string(reference.substr(dot + 1)));
    if (!def)
        throw std::invalid_argument("jsonui: unknown control " + std::string(reference));
    auto doc = value::MakeObject();
    doc.Set("namespace", value(def->ns));
    doc.Set(def->key, *def->json);
    return doc;
}

screen context::create_document(value document, std::string_view reference, bindings variables) {
    auto lib = library::WithDocument(p->lib, std::move(document));
    const auto dot = reference.find('.');
    if (dot == std::string_view::npos ||
        !lib->Find(std::string(reference.substr(0, dot)), std::string(reference.substr(dot + 1))))
        throw std::invalid_argument("jsonui: unknown control " + std::string(reference));
    auto state = std::make_unique<screen::impl>();
    state->lib = std::move(lib);
    state->reference = reference;
    state->variables = std::move(variables);
    state->resources = p->resources;
    return screen(std::move(state));
}

screen context::create(std::string_view reference, bindings variables) {
    if (!p->lib)
        throw std::logic_error("jsonui: load a resource pack first");
    auto dot = reference.find('.');
    if (dot == std::string_view::npos ||
        !p->lib->Find(std::string(reference.substr(0, dot)), std::string(reference.substr(dot + 1))))
        throw std::invalid_argument("jsonui: unknown control " + std::string(reference));
    auto s = std::make_unique<screen::impl>();
    s->lib = p->lib;
    s->reference = reference;
    s->variables = std::move(variables);
    s->resources = p->resources;
    return screen(std::move(s));
}

screen::screen(std::unique_ptr<impl> state) : p(std::move(state)) {
}

screen::~screen() = default;
screen::screen(screen&&) noexcept = default;
screen& screen::operator=(screen&&) noexcept = default;

void screen::set(std::string_view name, value v) {
    if (!name.starts_with('#'))
        throw std::invalid_argument("jsonui: binding name must start with #");
    for (const auto& path : p->widgets.external_write(name)) {
        std::erase_if(p->anim.bindingRecs, [&](const auto& item) {
            return item.first.starts_with(path + "|binding:");
        });
        p->dirty = true;
    }
    if (assign(p->data.global, name, std::move(v))) {
        p->dirty = true;
        if (p->report.structuralBindings.contains(std::string(name)))
            p->compile_dirty = true;
    }
}

bool screen::unset(std::string_view name) {
    if (!name.starts_with('#'))
        throw std::invalid_argument("jsonui: binding name must start with #");
    const bool removed = p->data.global.erase(std::string(name)) != 0;
    if (removed) {
        p->dirty = true;
        if (p->report.structuralBindings.contains(std::string(name)))
            p->compile_dirty = true;
    }
    return removed;
}

void screen::set_variable(std::string_view name, value v) {
    if (!name.starts_with('$'))
        throw std::invalid_argument("jsonui: variable name must start with $");
    if (assign(p->variables, name, std::move(v)))
        p->dirty = p->compile_dirty = true;
}

bool screen::unset_variable(std::string_view name) {
    if (!p->variables.erase(std::string(name)))
        return false;
    p->dirty = p->compile_dirty = true;
    return true;
}

void screen::set_ui_profile(ui_profile profile) {
    if (p->environment.profile != profile) {
        p->environment.profile = profile;
        p->dirty = p->compile_dirty = true;
    }
}

bool screen::set_input_mode(input_mode mode) {
    if (p->environment.inputMode == mode)
        return false;
    p->environment.inputMode = mode;
    p->dirty = p->compile_dirty = true;
    return true;
}

void screen::set_collection(std::string_view name, std::vector<bindings> rows) {
    for (const auto& path : p->widgets.external_write({}, name)) {
        std::erase_if(p->anim.bindingRecs, [&](const auto& item) {
            return item.first.starts_with(path + "|binding:");
        });
    }
    const std::string key(name);
    const bool identityChanged = p->data.collectionIdentities.erase(key) != 0;
    auto existing = p->data.collections.find(key);
    if (!identityChanged && existing != p->data.collections.end() && existing->second.size() == rows.size() &&
        std::equal(existing->second.begin(), existing->second.end(), rows.begin(),
                   [](const auto& a, const auto& b) {
                       if (a.size() != b.size())
                           return false;
                       return std::ranges::all_of(a, [&](const auto& entry) {
                           const auto found = b.find(entry.first);
                           return found != b.end() && equal(entry.second, found->second);
                       });
                   }))
        return;
    p->data.collections.insert_or_assign(key, std::move(rows));
    p->dirty = true;
}

void screen::set_collection_rows(std::string_view name, std::vector<collection_row> rows) {
    std::unordered_set<std::string> unique;
    std::vector<std::string> identities;
    std::vector<bindings> values;
    identities.reserve(rows.size());
    values.reserve(rows.size());
    for (auto& row : rows) {
        if (row.identity.empty() || !unique.insert(row.identity).second)
            throw std::invalid_argument("jsonui: collection identities must be nonempty and unique");
        identities.push_back(std::move(row.identity));
        values.push_back(std::move(row.properties));
    }
    set_collection(name, std::move(values));
    p->data.collectionIdentities.insert_or_assign(std::string(name), std::move(identities));
    p->dirty = true;
}

void screen::set_factory(std::string_view name, std::vector<factory_item> rows) {
    p->data.factories.insert_or_assign(std::string(name), std::move(rows));
    p->dirty = true;
}

void screen::set_services(services svc) {
    p->svc = std::move(svc);
    p->dirty = true;
}

void screen::evaluate_pending_sheet_updates() {
    if (p->output.revision && !p->anim.pendingUpdates.empty() &&
        std::ranges::any_of(p->anim.recs, [](const auto& entry) {
            return !entry.second.sheets.empty() && !entry.second.finished;
        }))
        layout(p->output.viewport);
}

void screen::fire(std::string_view event) {
    evaluate_pending_sheet_updates();
    p->widgets.cycle(p->output, event);
    p->anim.Fire(std::string(event));
    for (const auto& action : p->widgets.wheel_action(p->output, event, p->environment.inputMode))
        if (action != event)
            p->anim.Fire(action);
    p->dirty = true;
}

animation_notifications screen::take_animation_notifications() {
    auto result = std::move(p->anim.notifications);
    p->anim.notifications = {};
    std::stable_sort(result.events.begin(), result.events.end(), [](const auto& a, const auto& b) {
        return a.time < b.time;
    });
    return result;
}

clip_notifications screen::take_clip_notifications() {
    return std::exchange(p->clip_events.notifications, {});
}

bool screen::waiting_for_sprite_presentation() const {
    return std::ranges::any_of(p->anim.recs, [](const auto& entry) {
        const auto& rec = entry.second;
        return (rec.needsPresentation && !rec.presentedAt) || rec.WaitingForSheetExtent();
    });
}

bool screen::notify_sprites_rendered(std::size_t frame_revision, std::span<const presented_sprite> sprites) {
    if (frame_revision != p->output.revision || sprites.empty() || !waiting_for_sprite_presentation())
        return false;
    std::unordered_map<std::string_view, bool> owners;
    for (const auto& sprite : sprites) {
        if (sprite.control_index >= p->output.controls.size())
            continue;
        const auto& node = p->output.controls[sprite.control_index];
        const auto* renderer = node.properties.Find("renderer");
        const bool panorama = node.type == "custom" && renderer && renderer->IsString() &&
                              renderer->string == "panorama_renderer";
        if (node.type != "image" && node.type != "image_cycler" && !panorama)
            continue;
        const auto clipped = detail::clipped_bounds(node);
        if (clipped.width <= 0 || clipped.height <= 0)
            continue;
        const auto* allow_missing = node.properties.Find("allow_debug_missing_texture");
        if (sprite.texture == presented_texture::missing_placeholder && allow_missing &&
            !allow_missing->BoolOr(allow_missing->Integer().value_or(1) != 0))
            continue;
        owners[node.path] |= sprite.texture == presented_texture::ready;
    }
    bool changed = false;
    for (auto& [key, rec] : p->anim.recs) {
        const auto owner = owners.find(rec.ownerKey);
        if (owner == owners.end())
            continue;
        if (rec.needsPresentation && !rec.presentedAt) {
            rec.presentedAt = p->anim.now;
            changed = true;
        }
        if (owner->second && rec.WaitingForSheetExtent()) {
            rec.sheets[rec.step].extentPresentedAt = p->anim.now;
            changed = true;
        }
    }
    p->dirty |= changed;
    return changed;
}

void screen::set_control_property(std::string_view path, std::string_view property, value v) {
    if (!property.starts_with('#'))
        throw std::invalid_argument("jsonui: control property must start with #");
    p->widgets.set(path, property, std::move(v));
    p->dirty = true;
}

void screen::apply_input(const std::vector<input_event>& events) {
    apply_input_impl(events, nullptr);
}

std::vector<input_event> screen::apply_input_and_collect(const std::vector<input_event>& events) {
    std::vector<input_event> notifications;
    apply_input_impl(events, &notifications);
    return notifications;
}

void screen::apply_input_impl(const std::vector<input_event>& events,
                              std::vector<input_event>* notifications) {
    if (!events.empty())
        evaluate_pending_sheet_updates();
    for (const auto& event : events) {
        for (auto& write : p->widgets.apply(p->output, event, p->svc, notifications)) {
            if (write.collection.empty()) {
                if (assign(p->data.global, write.name, std::move(write.data)) &&
                    p->report.structuralBindings.contains(write.name))
                    p->compile_dirty = true;
            } else if (auto rows = p->data.collections.find(write.collection);
                       rows != p->data.collections.end() && write.row >= 0 &&
                       static_cast<std::size_t>(write.row) < rows->second.size()) {
                assign(rows->second[static_cast<std::size_t>(write.row)], write.name, std::move(write.data));
            }

            std::erase_if(p->anim.bindingRecs, [&](const auto& item) {
                return item.first.starts_with(write.path + "|binding:");
            });
        }
        if (event.phase == input_phase::activate)
            p->widgets.cycle(p->output, event.action);
        if ((event.phase == input_phase::activate || event.phase == input_phase::change ||
             event.phase == input_phase::hover_enter) &&
            !event.action.empty())
            p->anim.Fire(event.action);
        p->dirty = true;
    }
}

void screen::update(double dt) {
    if (!std::isfinite(dt) || dt < 0)
        throw std::invalid_argument("jsonui: invalid elapsed time");
    if (!std::isfinite(p->anim.now + dt))
        throw std::invalid_argument("jsonui: elapsed time overflow");
    const double end = p->anim.now + dt;
    p->anim.explicitUpdates = true;
    if (end > p->anim.now && (p->dirty || p->anim.animating))
        p->anim.pendingUpdates.push_back({p->anim.now, end});
    p->anim.now = end;
    if (dt > 0) {
        const bool scrolling = p->widgets.update_scroll(p->output, dt);
        p->dirty |= p->anim.animating || scrolling;
    }
}

void screen::invalidate() {
    p->dirty = true;
    if (p->resources)
        p->resources->invalidate();
}

const frame& screen::layout(extent viewport) {
    if (!std::isfinite(viewport.width) || !std::isfinite(viewport.height) || viewport.width <= 0 ||
        viewport.height <= 0)
        throw std::invalid_argument("jsonui: invalid viewport");
    if (p->compile_dirty) {
        p->report = {};
        p->tree = engine::BuildTree(*p->lib, p->reference, p->variables, p->report, true, &p->data.global,
                                    p->environment);
        p->invalidStaticControls = p->report.invalidControls;
        p->compile_dirty = false;
        p->dirty = true;
        ++p->compilations;
    }
    if (!p->dirty && p->output.viewport.width == viewport.width &&
        p->output.viewport.height == viewport.height)
        return p->output;
    p->report.invalidControls = p->invalidStaticControls;
    auto svc = p->svc;
    svc.anim = &p->anim;

    bindings stateScratch, overrideScratch;
    const auto externalState = svc.controlProperties;
    const auto externalOverride = svc.controlOverrides;
    const auto combine = [](auto& scratch, const auto& callback, const auto& local,
                            std::string_view path) -> const bindings* {
        scratch.clear();
        if (callback) {
            if (const auto* provided = callback(path))
                scratch = *provided;
        }
        if (const auto it = local.find(std::string(path)); it != local.end()) {
            for (const auto& [name, data] : it->second)
                scratch.insert_or_assign(name, data);
        }
        return scratch.empty() ? nullptr : &scratch;
    };
    svc.controlProperties = [&](std::string_view path) {
        return combine(stateScratch, externalState, p->widgets.properties, path);
    };
    svc.controlOverrides = [&](std::string_view path) {
        return combine(overrideScratch, externalOverride, p->widgets.overrides, path);
    };
    svc.scrollStates = &p->widgets.scroll_states;
    std::unordered_map<std::string, engine::ScrollStatus> scrollStatus;
    for (const auto& [path, state] : p->widgets.scroll_states)
        scrollStatus.emplace(path, state.status);
    svc.scrollStatus = &scrollStatus;
    auto radios = svc.radioSelection ? *svc.radioSelection : std::unordered_map<std::string, int>{};
    for (const auto& [group, index] : p->widgets.radio_selection)
        radios.insert_or_assign(group, index);
    svc.radioSelection = &radios;
    auto cyclerPages = svc.cyclerPages ? *svc.cyclerPages : std::unordered_map<std::string, std::size_t>{};
    for (const auto& [path, page] : p->widgets.cycler_pages)
        cyclerPages.insert_or_assign(path, page);
    svc.cyclerPages = &cyclerPages;
    auto wheelSelections =
        svc.wheelSelections ? *svc.wheelSelections : std::unordered_map<std::string, int>{};
    for (const auto& [path, slice] : p->widgets.wheel_selections)
        wheelSelections.insert_or_assign(path, slice);
    svc.wheelSelections = &wheelSelections;
    if (p->resources) {
        auto res = p->resources;
        if (!svc.localize)
            svc.localize = [res](const std::string& name) {
                return res->localize(name);
            };
        if (!svc.textureAsset)
            svc.textureAsset = [res](std::string_view name, std::string_view file_system) {
                return res->texture(name, file_system);
            };
    }
    engine::BuildReport specializedFactories;
    svc.factoryTemplate = [this](engine::DeferredFactory& factory) {
        return engine::CompileFactory(*p->lib, factory, p->report);
    };
    svc.specializedFactoryTemplate = [this, &specializedFactories](engine::DeferredFactory& factory,
                                                                   const engine::Vars& vars) {
        return engine::SpecializeFactory(*p->lib, factory, vars, specializedFactories);
    };
    auto fallback = svc.animDef;
    svc.animDef = [this, fallback](const std::string& name, const std::string& ns) {
        auto v = p->animation(name, ns);
        return v.IsObject() || !fallback ? v : fallback(name, ns);
    };
    p->output.viewport = viewport;
    p->output.mode = p->environment.inputMode;
    p->output.controls.clear();
    p->output.draws.clear();
    auto previous = std::move(p->anim.liveInstances);
    p->anim.liveInstances.clear();
    if (p->tree) {
        std::unique_ptr<engine::LNode> result;
        std::unordered_map<std::string, engine::ScrollState> placedScrolls;
        bool scrollBindingsChanged = false;
        const auto collectScrolls = [&](const auto& self, const engine::LNode& node) -> void {
            if (node.scrollState) {
                const auto& state = *node.scrollState;
                const auto it = scrollStatus.find(node.instanceKey);
                const auto before = it == scrollStatus.end() ? engine::ScrollStatus{} : it->second;
                scrollBindingsChanged |= before != state.status;
                scrollStatus.insert_or_assign(node.instanceKey, state.status);
                placedScrolls.emplace(node.instanceKey, state);
            }
            for (const auto& child : node.kids)
                self(self, *child);
        };
        for (int pass = 0; pass < 8; ++pass) {
            specializedFactories.nodes = 0;
            specializedFactories.invalidControls.clear();
            p->report.invalidControls = p->invalidStaticControls;
            result = engine::EvaluateTree(*p->tree, p->data, svc, viewport.width, viewport.height,
                                          &p->report.invalidControls);
            placedScrolls.clear();
            scrollBindingsChanged = false;
            if (result)
                collectScrolls(collectScrolls, *result);
            if (!p->anim.replayNeeded && !scrollBindingsChanged)
                break;
        }
        for (const auto& [path, state] : placedScrolls)
            p->widgets.commit_scroll(path, state);
        if (result)
            emit(p->output, *result, p->clip_events);
    } else {
        p->anim.bindingRecs.clear();
        p->anim.anchoredOffsets.clear();
        p->anim.imageSlices.clear();
        p->anim.recs.clear();
        p->anim.animating = false;
    }
    p->report.missingControls.merge(specializedFactories.missingControls);
    p->report.unresolvedVariables.merge(specializedFactories.unresolvedVariables);
    p->report.invalidControls.merge(specializedFactories.invalidControls);
    p->widgets.prune(previous, p->anim.liveInstances);
    std::erase_if(p->clip_events.clipped_controls, [&](const auto& path) {
        return !p->anim.liveInstances.contains(path);
    });
    for (const auto& node : p->output.controls)
        if (!node.enabled && node.type == "selection_wheel")
            p->widgets.wheel_selections.erase(node.path);
    std::stable_sort(p->output.draws.begin(), p->output.draws.end(), [&](auto a, auto b) {
        return p->output.controls[a.control_index].layer < p->output.controls[b.control_index].layer;
    });
    p->anim.pendingUpdates.clear();
    p->dirty = false;
    p->output.revision = ++p->evaluations;
    return p->output;
}

const build_report& screen::report() const {
    return p->report;
}

bool screen::animating() const {
    return p->anim.animating || p->widgets.scrolling();
}

size_t screen::evaluation_count() const {
    return p->evaluations;
}

size_t screen::compilation_count() const {
    return p->compilations;
}

void binding_writer::set(std::string_view name, value v) {
    target.set(name, std::move(v));
}

bool rect::contains(float px, float py) const noexcept {
    return width > 0 && height > 0 && px >= x && py >= y && px < x + width && py < y + height;
}

const control* frame::hit_test(float x, float y) const noexcept {
    return detail::pointer_hit(*this, x, y);
}

bool detail::pointer_candidate(const control& c, float x, float y) noexcept {
    return c.enabled && c.bounds.contains(x, y) && c.clip.contains(x, y) &&
           (c.type == "button" || c.type == "toggle" || c.type == "slider" || c.type == "edit_box" ||
            c.type == "input_panel" || c.type == "scroll_view" || c.type == "dropdown" ||
            c.type == "slider_box" || c.type == "tooltip_trigger" || c.type == "selection_wheel" ||
            c.scroll_track.height > 0);
}

bool detail::transparent_tooltip(const control& c) noexcept {
    if (c.type != "tooltip_trigger")
        return false;
    const auto* consume = c.properties.Find("consume_hover_events");
    return consume && !consume->BoolOr(true);
}

const control* detail::pointer_hit(const frame& scene, float x, float y) noexcept {
    const control* best = nullptr;
    const auto modal = modal_boundary(scene);
    for (std::size_t i = 0; i < scene.controls.size(); ++i) {
        const auto& c = scene.controls[i];
        if (!within(scene, i, modal) || !pointer_candidate(c, x, y))
            continue;
        if (!best || best->layer <= c.layer)
            best = &c;
    }
    return best;
}
}
