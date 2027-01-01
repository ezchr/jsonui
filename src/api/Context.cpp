#include "jsonui/detail/InputNavigation.hpp"
#include "jsonui/detail/UiColor.hpp"
#include "jsonui/detail/WidgetState.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <jsonui/jsonui.hpp>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace jsonui {
namespace {
using library = engine::UiLibrary;

// Some server menus poll a single fixed collection row per title route.
// Only the active route supplies content. Leave ordinary collections and
// controls with cross-control dependencies on the normal evaluation path.
void prepareMenuSlots(engine::Node& form) {
    for (auto& child : form.children) {
        auto& slot = *child;
        if (slot.type != "collection_panel" || slot.factoryControls.size() != 1 ||
            !slot.children.empty() || slot.gridTemplate || slot.bindings.size() != 3)
            continue;
        const auto* visible = slot.props.Find("visible");
        const auto* enabled = slot.props.Find("enabled");
        const auto* bag = slot.props.Find("property_bag");
        const auto* ids = bag ? bag->Find("#collection_length") : nullptr;
        if (!visible || visible->BoolOr(true) || !enabled || enabled->BoolOr(true) ||
            !ids || ids->ArrayOrEmpty().size() != 1 ||
            ids->ArrayOrEmpty().front().StringOrEmpty() != slot.factoryControls.front().first)
            continue;
        bool poll = false;
        const value *show = nullptr, *enable = nullptr;
        for (const auto& binding : slot.bindings) {
            if (binding.Find("source_control_name"))
                break;
            const auto* name = binding.Find("binding_name");
            const auto* alias = binding.Find("binding_name_override");
            const auto* target = binding.Find("target_property_name");
            if (name && alias && name->StringOrEmpty() == "#menu_slot_poll" &&
                alias->StringOrEmpty() == "#collection_length")
                poll = true;
            else if (target && target->StringOrEmpty() == "#visible")
                show = binding.Find("source_property_name");
            else if (target && target->StringOrEmpty() == "#enabled")
                enable = binding.Find("source_property_name");
        }
        if (poll && show && enable && *show == *enable && show->StringOrEmpty().contains("#title_text"))
            slot.deferDisabledPanel = true;
    }
}

input_mode initial_input_mode(const bindings& natives) {
    const auto flag = [&](const char* name) {
        const auto it = natives.find(name);
        return it != natives.end() && it->second.BoolOr();
    };
    if (flag("$gamepad_and_mouse"))
        return input_mode::gamepad_and_mouse;
    if (flag("$game_pad"))
        return input_mode::gamepad;
    if (flag("$touch"))
        return input_mode::touch;
    return flag("$mouse") ? input_mode::keyboard_mouse : input_mode::none;
}

bool assign(bindings& map, std::string_view key, value v) {
    auto it = map.find(std::string(key));
    if (it != map.end()) {
        if (it->second == v)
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
    if (value->IsInteger())
        return value->IntegerOr() != 0;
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
            notifications.events.push_back({name->StringOrEmpty(), n.instanceKey, n.collection, n.index, outside});
        else
            ++notifications.dropped;
    }
};

void emit(frame& out, const engine::LNode& n, clip_event_state& clip_events, std::optional<rect> mask = {},
          bool clipping = true, bool draw_subtree = true, std::size_t parent = no_control,
          std::size_t* retained = nullptr) {
    if (!n.visible || !n.paint)
        return;
    const rect bounds{n.ax, n.ay, n.w, n.h};
    const auto viewport = rect{0, 0, out.viewport.width, out.viewport.height};
    clipping = clip_flag(n, "allow_clipping", clipping);
    if (const auto* port = n.scrollClipSource) {
        const rect box{port->ax, port->ay, port->w, port->h};
        mask = mask ? intersect(*mask, box) : box;
    }
    if (clip_flag(n, "clips_children", false)) {
        const float width = std::max(0.f, bounds.width), height = std::max(0.f, bounds.height);
        if (mask && draw_subtree)
            draw_subtree = mask_intersects_bounds(*mask, {bounds.x, bounds.y, width, height});
        float x = 0, y = 0;
        if (const auto* offset = n.Get("clip_offset"); offset && offset->IsArray()) {
            const auto component = [&](std::size_t axis) {
                if (axis >= offset->ArrayOrEmpty().size())
                    return 0.f;
                const auto& value = offset->ArrayOrEmpty()[axis];
                const float inset = value.IsBool() ? static_cast<float>(value.BoolOr())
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
    const auto index = retained ? (*retained)++ : out.controls.size();
    if (retained) {
        // A single scroll-only pass preserves the preorder of every painted node.
        // Reuse owned strings, bindings, property bags and lines. Recompute clipping
        // and the draw list, since rows can enter or leave the viewport.
        auto& control = out.controls[index];
        control.bounds = bounds;
        control.clip = clip;
        control.scroll_offset = n.scrollOffset;
    } else {
        out.controls.push_back({n.id, n.instanceKey, n.type, n.collection, n.index, n.layer, bounds, clip,
                                n.alpha, n.enabled, n.text, n.p, n.bag, n.lines, parent, n.scrollOffset,
                                n.scrollRange});
        auto& control = out.controls.back();
        control.scroll_content = n.scrollContent;
        control.scroll_horizontal = n.scrollHorizontal;
        control.scroll_viewport_length = n.scrollViewportLength;
        if (n.IsImage() || n.IsLabel()) {
            auto* color = control.properties.Find("color");
            if (color)
                *color = engine::ReadUiColor(*color, engine::WhiteUiColor(), true);
            if (n.IsLabel())
                if (auto* locked = control.properties.Find("locked_color"))
                    *locked = engine::ReadUiColor(*locked, color ? *color : engine::WhiteUiColor(), true);
        }
        control.slider_start = n.sliderStart;
        control.slider_end = n.sliderEnd;
        control.slider_thumb = {n.sliderThumb[0], n.sliderThumb[1], n.sliderThumb[2], n.sliderThumb[3]};
        control.slider_vertical = n.sliderVertical;
        control.slider_progress_ratio = n.sliderProgressRatio;
        control.nine_slice_override = n.nineSliceOverride;
        control.cycle_page = n.cyclePage;
        control.cycle_pages = n.cyclePages;
        control.wheel_slice = n.wheelSlice;
        control.wheel_states = n.wheelStates;
        control.scroll_gesture = n.scrollGesture;
        control.scroll_gesture_motion = n.scrollGestureMotion;
        control.touch_scrollbar = n.touchScrollbar;
        control.scroll_track = {n.scrollTrackX, n.scrollTrackTop, n.scrollTrackWidth, n.scrollTrackHeight};
        control.scroll_max = n.scrollMax;
        if (n.scrollMax > 0)
            for (auto at = parent; at != no_control; at = out.controls[at].parent_index) {
                if (out.controls[at].type == "scroll_view") {
                    out.controls[at].scroll_thumb_index = index;
                    break;
                }
            }
        if (n.type == "slider" || n.type == "toggle" || n.type == "edit_box" || n.type == "dropdown")
            control.binding_specs = n.src->bindings;
        if (n.bag.Find("#edit_display_text")) {
            const auto* source = n.src->props.Find("text");
            if (source && source->IsString() && source->StringOrEmpty().starts_with('#')) {
                control.text_binding = source->StringOrEmpty();
                control.binding_specs = n.src->bindings;
            }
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
        emit(out, *kid, clip_events, mask, clipping, draw_subtree, index, retained);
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

    bool HasCollection(const std::string& name) const override {
        return collections.find(name) != collections.end();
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
    jsonui::platform profile = jsonui::platform::windows_desktop;
    bindings natives = jsonui::native_variables(jsonui::platform::windows_desktop);
    std::shared_ptr<library> lib;
    std::vector<std::filesystem::path> roots;
    texture_mounts mounts;
    std::vector<std::string> problems;
    bool packs = true;
    std::shared_ptr<assets> resources;
    std::shared_ptr<font_system> fonts = std::make_shared<font_system>();
    std::string locale = "en_US";
};

struct screen::impl {
    std::shared_ptr<library> lib;
    std::string reference;
    bindings variables;
    data_source data;
    services svc;
    std::shared_ptr<assets> resources;
    std::shared_ptr<const font_system> fonts;
    float gui_scale = 1;
    input_mode mode = input_mode::keyboard_mouse;
    bindings environmentOverrides;
    bindings compiledGlobals;
    std::unordered_map<std::string, float> scroll_ranges;
    std::unordered_set<std::string> scroll_force_latched;
    std::vector<sound_event> sounds;
    engine::AnimHost anim;
    clip_event_state clipEvents;
    detail::widget_state widgets;
    build_report report;
    std::unique_ptr<engine::Node> tree;
    // The previous evaluation; layout reuses every control whose inputs did not change.
    engine::EvaluationCache cache;
    evaluation_stats stats;
    std::uint64_t content_generation = 0;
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

bool context::load(std::vector<std::filesystem::path> roots, bool packs, texture_mounts mounts) {
    auto candidate = std::make_shared<library>();
    std::vector<std::string> paths;
    paths.reserve(roots.size());
    for (auto& path : roots)
        paths.push_back(path.string());
    if (packs)
        candidate->SetPackRoots(std::move(paths));
    else
        candidate->SetRoots(std::move(paths));
    candidate->SetNativeVariables(p->natives);
    const bool scanned = candidate->Scan();
    candidate->GlobalVariables();
    p->problems = candidate->Problems();

    if (!scanned)
        return false;
    p->resources = std::make_shared<assets>(packs ? roots : std::vector<std::filesystem::path>{}, mounts);
    p->resources->load_language(p->locale);
    auto fonts = std::make_shared<font_system>();
    fonts->set_locale(p->locale);
    fonts->load(packs ? roots : std::vector<std::filesystem::path>{});
    p->fonts = std::move(fonts);
    p->lib = std::move(candidate);
    p->roots = std::move(roots);
    p->mounts = std::move(mounts);
    p->packs = packs;
    return true;
}

void context::set_platform(jsonui::platform profile) {
    p->profile = profile;
    set_native_variables(jsonui::native_variables(profile));
}

jsonui::platform context::current_platform() const {
    return p->profile;
}

void context::set_native_variable(std::string_view name, value v) {
    if (!name.starts_with('$'))
        throw std::invalid_argument("jsonui: variable name must start with $");
    auto natives = p->natives;
    natives.insert_or_assign(std::string(name), std::move(v));
    set_native_variables(std::move(natives));
}

void context::set_native_variables(bindings natives) {
    p->natives = std::move(natives);
    if (p->lib)
        p->lib->SetNativeVariables(p->natives);
}

const bindings& context::native_variables() const {
    return p->natives;
}

std::shared_ptr<const jsonui::assets> context::resources() const {
    return p->resources;
}

std::shared_ptr<const font_system> context::fonts() const {
    return p->fonts;
}

void context::set_asset_roots(std::vector<std::filesystem::path> roots) {
    p->resources = std::make_shared<assets>(roots);
    p->resources->load_language(p->locale);
    auto fonts = std::make_shared<font_system>();
    fonts->set_locale(p->locale);
    fonts->load(std::move(roots));
    p->fonts = std::move(fonts);
}

void context::set_locale(std::string locale) {
    p->locale = std::move(locale);
    if (p->resources)
        p->resources->load_language(p->locale);
    auto fonts = std::make_shared<font_system>();
    fonts->set_locale(p->locale);
    fonts->load(p->resources ? p->resources->roots() : std::vector<std::filesystem::path>{});
    p->fonts = std::move(fonts);
}

bool context::load_packs(std::vector<std::filesystem::path> roots) {
    return load(std::move(roots), true);
}

bool context::load_packs(std::vector<std::filesystem::path> roots, texture_mounts mounts) {
    return load(std::move(roots), true, std::move(mounts));
}

bool context::load_ui_directories(std::vector<std::filesystem::path> roots) {
    return load(std::move(roots), false);
}

bool context::reload() {
    return load(p->roots, p->packs, p->mounts);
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
    auto base = p->lib;
    if (!base) {
        base = std::make_shared<library>();
        base->SetNativeVariables(p->natives);
    }
    auto lib = library::WithDocument(std::move(base), std::move(document));
    const auto dot = reference.find('.');
    if (dot == std::string_view::npos ||
        !lib->Find(std::string(reference.substr(0, dot)), std::string(reference.substr(dot + 1))))
        throw std::invalid_argument("jsonui: unknown control " + std::string(reference));
    auto state = std::make_unique<screen::impl>();
    state->lib = std::move(lib);
    state->reference = reference;
    state->variables = std::move(variables);
    state->resources = p->resources;
    state->fonts = p->fonts;
    state->mode = initial_input_mode(p->natives);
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
    s->fonts = p->fonts;
    s->mode = initial_input_mode(p->natives);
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
        ++p->anim.bindingRecChanges;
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

void screen::set_collection(std::string_view name, std::vector<bindings> rows) {
    for (const auto& path : p->widgets.external_write({}, name)) {
        ++p->anim.bindingRecChanges;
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
                           return found != b.end() && entry.second == found->second;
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

void screen::set_gui_scale(float scale) {
    if (!std::isfinite(scale) || scale <= 0)
        throw std::invalid_argument("jsonui: invalid gui scale");
    if (p->gui_scale != scale) {
        p->gui_scale = scale;
        p->dirty = true;
    }
}

bool screen::set_input_mode(input_mode mode) {
    if (p->mode == mode)
        return false;
    p->mode = mode;
    p->environmentOverrides.insert_or_assign("$mouse", value(mode == input_mode::keyboard_mouse));
    p->environmentOverrides.insert_or_assign("$touch", value(mode == input_mode::touch));
    p->environmentOverrides.insert_or_assign("$game_pad", value(mode == input_mode::gamepad));
    p->environmentOverrides.insert_or_assign("$gamepad_and_mouse", value(mode == input_mode::gamepad_and_mouse));
    p->compile_dirty = p->dirty = true;
    return true;
}

void screen::set_ui_profile(ui_profile profile) {
    const bool pocket = profile == ui_profile::pocket;
    if (assign(p->environmentOverrides, "$pocket_screen", value(pocket))) {
        p->environmentOverrides.insert_or_assign("$desktop_screen", value(!pocket));
        p->compile_dirty = p->dirty = true;
    }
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
    for (const auto& action : p->widgets.wheel_action(p->output, event, p->mode))
        if (action != event)
            p->anim.Fire(action);
    p->dirty = true;
}

clip_notifications screen::take_clip_notifications() {
    return std::exchange(p->clipEvents.notifications, {});
}

animation_notifications screen::take_animation_notifications() {
    auto result = std::move(p->anim.notifications);
    p->anim.notifications = {};
    std::stable_sort(result.events.begin(), result.events.end(), [](const auto& a, const auto& b) {
        return a.time < b.time;
    });
    return result;
}

std::vector<sound_event> screen::take_sounds() {
    return std::exchange(p->sounds, {});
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
                              renderer->StringOrEmpty() == "panorama_renderer";
        if (node.type != "image" && node.type != "image_cycler" && !panorama)
            continue;
        const auto clipped = detail::clipped_bounds(node);
        if (clipped.width <= 0 || clipped.height <= 0)
            continue;
        const auto* allow_missing = node.properties.Find("allow_debug_missing_texture");
        if (sprite.texture == presented_texture::missing_placeholder && allow_missing &&
            !allow_missing->BoolOr(!allow_missing->IsInteger() || allow_missing->IntegerOr(1) != 0))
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
    if (property == "#force_scroll_to_end")
        p->scroll_force_latched.erase(std::string(path));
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

void screen::apply_input_impl(const std::vector<input_event>& events, std::vector<input_event>* notifications) {
    if (!events.empty())
        evaluate_pending_sheet_updates();
    auto svc = p->svc;
    if (!svc.fonts && !svc.textWidth)
        svc.fonts = p->fonts;
    svc.guiScale = p->gui_scale;
    for (const auto& event : events) {
        for (auto& write : p->widgets.apply(p->output, event, svc, notifications)) {
            if (write.collection.empty()) {
                if (assign(p->data.global, write.name, std::move(write.data)) &&
                    p->report.structuralBindings.contains(write.name))
                    p->compile_dirty = true;
            } else if (auto rows = p->data.collections.find(write.collection);
                       rows != p->data.collections.end() && write.row >= 0 &&
                       static_cast<std::size_t>(write.row) < rows->second.size()) {
                assign(rows->second[static_cast<std::size_t>(write.row)], write.name, std::move(write.data));
            }

            ++p->anim.bindingRecChanges;
            std::erase_if(p->anim.bindingRecs, [&](const auto& item) {
                return item.first.starts_with(write.path + "|binding:");
            });
        }
        if ((event.phase == input_phase::activate || event.phase == input_phase::change) &&
            !event.action.empty()) {
            p->widgets.cycle(p->output, event.action);
            p->anim.Fire(event.action);
            for (const auto& action : p->widgets.wheel_action(p->output, event.action, p->mode))
                if (action != event.action)
                    p->anim.Fire(action);
        }
        if (event.phase == input_phase::activate && p->sounds.size() < 256) {
            for (const auto& c : p->output.controls) {
                if (c.path != event.path)
                    continue;
                if (c.type == "button" || c.type == "toggle" || c.type == "dropdown") {
                    const auto* name = c.properties.Find("sound_name");
                    const auto* volume = c.properties.Find("sound_volume");
                    const auto* pitch = c.properties.Find("sound_pitch");
                    sound_event sound;
                    sound.name = name && name->IsString() ? name->StringOrEmpty() : "random.click";
                    sound.volume =
                        volume && volume->IsNumber() ? static_cast<float>(volume->NumberOr()) : 1.f;
                    sound.pitch = pitch && pitch->IsNumber() ? static_cast<float>(pitch->NumberOr()) : 1.f;
                    sound.control_path = c.path;
                    if (!sound.name.empty())
                        p->sounds.push_back(std::move(sound));
                }
                break;
            }
        }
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
    if (p->widgets.update_scroll(p->output, dt))
        p->dirty = true;
    if (dt > 0 && p->anim.animating)
        p->dirty = true;
}

void screen::invalidate() {
    p->dirty = true;
    ++p->content_generation;
    if (p->resources)
        p->resources->invalidate();
}

const frame& screen::layout(extent viewport) {
    if (!std::isfinite(viewport.width) || !std::isfinite(viewport.height) || viewport.width <= 0 ||
        viewport.height <= 0)
        throw std::invalid_argument("jsonui: invalid viewport");
    if (p->compile_dirty) {
        p->report = {};
        p->cache.Reset();
        p->compiledGlobals = p->lib->GlobalVariables();
        for (const auto& [name, setting] : p->environmentOverrides)
            p->compiledGlobals.insert_or_assign(name, setting);
        p->tree = engine::BuildTree(*p->lib, p->reference, p->variables, p->report, true, &p->data.global,
                                   &p->compiledGlobals);
        p->compile_dirty = false;
        p->dirty = true;
        ++p->compilations;
    }
    if (!p->dirty && p->output.viewport.width == viewport.width &&
        p->output.viewport.height == viewport.height)
        return p->output;
    auto svc = p->svc;
    svc.cacheHostReads = true; // The internal host snapshot is immutable during layout.
    svc.anim = &p->anim;
    if (!svc.fonts && !svc.textWidth)
        svc.fonts = p->fonts;
    svc.guiScale = p->gui_scale;
    svc.cyclerPages = &p->widgets.cycler_pages;
    svc.wheelSelections = &p->widgets.wheel_selections;
    svc.contentGeneration = p->content_generation;

    bindings stateScratch, overrideScratch;
    const auto externalState = svc.controlProperties;
    const auto externalOverride = svc.controlOverrides;
    const auto combine = [](auto& scratch, const auto& callback, const auto& local,
                            std::string_view path) -> const bindings* {
        // Most controls have no state: answer without copying or building a key.
        const bindings* provided = callback ? callback(path) : nullptr;
        if (local.empty())
            return provided && !provided->empty() ? provided : nullptr;
        thread_local std::string key;
        key.assign(path);
        const auto it = local.find(key);
        if (it == local.end())
            return provided && !provided->empty() ? provided : nullptr;
        if (!provided)
            return it->second.empty() ? nullptr : &it->second;
        scratch = *provided;
        for (const auto& [name, data] : it->second)
            scratch.insert_or_assign(name, data);
        return scratch.empty() ? nullptr : &scratch;
    };
    svc.controlProperties = [&](std::string_view path) {
        return combine(stateScratch, externalState, p->widgets.properties, path);
    };
    svc.controlOverrides = [&](std::string_view path) {
        return combine(overrideScratch, externalOverride, p->widgets.overrides, path);
    };
    auto offsets = svc.scrollOffsets ? *svc.scrollOffsets : std::unordered_map<std::string, float>{};
    for (const auto& [path, offset] : p->widgets.scroll_offsets)
        offsets.insert_or_assign(path, offset);
    svc.scrollOffsets = &offsets;
    svc.scrollElastic = [&](const std::string& path) { return p->widgets.scroll_gestures.contains(path); };
    svc.touchScrollbarAlpha = [&](const std::string& path) -> std::optional<float> {
        const auto it = p->widgets.thumb_fades.find(path);
        return it == p->widgets.thumb_fades.end() ? std::nullopt : std::optional<float>(it->second.alpha);
    };
    auto radios = svc.radioSelection ? *svc.radioSelection : std::unordered_map<std::string, int>{};
    for (const auto& [group, index] : p->widgets.radio_selection)
        radios.insert_or_assign(group, index);
    svc.radioSelection = &radios;
    if (p->resources) {
        auto res = p->resources;
        if (!svc.textureAsset)
            svc.textureAsset = [res, host = svc.textureSize](std::string_view name, std::string_view provider)
                -> std::optional<texture_asset> {
                if (auto asset = res->texture(name, provider))
                    return asset;
                texture_asset supplied;
                return host && host(std::string(name), supplied.width, supplied.height)
                           ? std::optional(supplied) : std::nullopt;
            };
        if (!svc.localize)
            svc.localize = [res](const std::string& name) {
                return res->localize(name);
            };
        if (!svc.textureSize)
            svc.textureSize = [res](const std::string& name, int& w, int& h) {
                auto texture = res->texture(name);
                if (!texture || !texture->width || !texture->height)
                    return false;
                w = texture->width;
                h = texture->height;
                return true;
            };
        if (!svc.textureBaseSize)
            svc.textureBaseSize = [res](const std::string& name, int& w, int& h) {
                auto texture = res->texture(name);
                if (!texture || !texture->metadata.baseW || !texture->metadata.baseH)
                    return false;
                w = texture->metadata.baseW;
                h = texture->metadata.baseH;
                return true;
            };
        if (!svc.textureAnimation)
            svc.textureAnimation = [res](const std::string& name) {
                auto texture = res->texture(name);
                return texture ? texture->metadata.animation
                               : std::shared_ptr<const engine::AsepriteAnimation>{};
            };
    }
    svc.factoryTemplate = [this](engine::DeferredFactory& factory) {
        if (factory.attempted)
            return factory.compiled;
        auto node = engine::CompileFactory(*p->lib, factory, p->report, &p->compiledGlobals);
        if (node && p->reference == "server_form.third_party_server_screen") {
            prepareMenuSlots(*node);
            engine::MarkHiddenBranches(*node);
        }
        return node;
    };
    build_report specializedReport;
    svc.controlDiagnostics = &specializedReport.invalidControls;
    svc.specializedFactoryTemplate = [this, &specializedReport](const engine::DeferredFactory& factory,
                                                               const engine::Vars& vars) {
        return engine::SpecializeFactory(*p->lib, factory, vars, specializedReport, &p->compiledGlobals);
    };
    auto fallback = svc.animDef;
    svc.animDef = [this, fallback](const std::string& name, const std::string& ns) {
        auto v = p->animation(name, ns);
        return v.IsObject() || !fallback ? v : fallback(name, ns);
    };
    std::unordered_map<std::string, float> writes;
    std::unordered_set<std::string> forced;
    svc.scrollRanges = &p->scroll_ranges;
    svc.scrollForceLatched = &p->scroll_force_latched;
    svc.scrollForceWrites = &forced;
    svc.scrollWrites = &writes;
    p->output.viewport = viewport;
    p->output.mode = p->mode;
    bool reuseOutput = false;
    // The previous live set views keys in the previous trees, which the cache retains until pruned.
    p->cache.retainRetired = true;
    auto previous = std::move(p->anim.liveInstances);
    auto previousStorage = std::move(p->anim.liveStorage);
    p->anim.liveInstances.clear();
    p->anim.liveStorage.clear();
    // About as many controls as last time: size the set once instead of rehashing while it grows.
    p->anim.liveInstances.reserve(previous.size());
    if (p->tree) {
        static const bool incremental = !std::getenv("JSONUI_NO_INCREMENTAL");
        if (!incremental)
            p->cache.Reset();
        const auto* result =
            engine::EvaluateTree(*p->tree, p->data, svc, p->cache, viewport.width, viewport.height);
        p->stats.reused = p->cache.reusedControls;
        p->stats.rebuilt = p->cache.rebuiltControls;
        p->stats.passes = 1;
        for (int pass = 1; pass < 8 && p->anim.replayNeeded; ++pass) {
            result = engine::EvaluateTree(*p->tree, p->data, svc, p->cache, viewport.width, viewport.height);
            p->stats.reused += p->cache.reusedControls;
            p->stats.rebuilt += p->cache.rebuiltControls;
            ++p->stats.passes;
        }
        p->stats.volatile_reasons = p->cache.volatileReasons;
        // A replay may have replaced the tree before its final pass. Only a single unchanged
        // pass can reuse the public frame, which owns copies of the controls and property bags.
        reuseOutput = result && p->cache.keptLayout && p->stats.passes == 1;
        if (!reuseOutput) {
            p->output.draws.clear();
            if (result && p->cache.scrollPlacementOnly && p->stats.passes == 1) {
                std::size_t cursor = 0;
                emit(p->output, *result, p->clipEvents, {}, true, true, no_control, &cursor);
            } else {
                p->output.controls.clear();
                if (result)
                    emit(p->output, *result, p->clipEvents);
            }
        }
    } else {
        p->output.controls.clear();
        p->output.draws.clear();
        p->cache.Reset();
        ++p->anim.bindingRecChanges;
        p->anim.bindingRecs.clear();
        p->anim.recs.clear();
        p->anim.activeWidgetArtwork.clear();
        p->anim.animating = false;
    }
    p->widgets.prune(previous, p->anim.liveInstances);
    p->report.structuralBindings.merge(specializedReport.structuralBindings);
    p->report.missingControls.merge(specializedReport.missingControls);
    p->report.unresolvedVariables.merge(specializedReport.unresolvedVariables);
    p->report.invalidControls.merge(specializedReport.invalidControls);
    std::erase_if(p->clipEvents.clipped_controls, [&](const auto& key) {
        return !p->anim.liveInstances.contains(std::string_view(key));
    });
    std::erase_if(p->anim.imageSlices, [&](const auto& entry) {
        return !p->anim.liveInstances.contains(std::string_view(entry.first));
    });
    std::erase_if(p->anim.anchoredOffsets, [&](const auto& entry) {
        return !p->anim.liveInstances.contains(std::string_view(entry.first));
    });
    previous.clear();
    p->cache.ReleaseRetired();
    p->scroll_ranges.clear();
    p->scroll_force_latched = std::move(forced);
    for (auto& [key, v] : writes) {
        if (key.starts_with("\x01range:"))
            p->scroll_ranges[key.substr(7)] = v;
        else
            p->widgets.reset_scroll_motion(key, v);
    }
    const auto layer_less = [&](const auto& a, const auto& b) {
        return p->output.controls[a.control_index].layer < p->output.controls[b.control_index].layer;
    };
    auto& draws = p->output.draws;
    if (!reuseOutput && !std::is_sorted(draws.begin(), draws.end(), layer_less))
        std::stable_sort(draws.begin(), draws.end(), layer_less);
    p->dirty = false;
    p->anim.pendingUpdates.clear();
    p->output.revision = ++p->evaluations;
    return p->output;
}

const build_report& screen::report() const {
    return p->report;
}

bool screen::animating() const {
    return p->anim.animating || p->widgets.scrolling();
}

const evaluation_stats& screen::last_evaluation() const noexcept {
    return p->stats;
}

void screen::collect_volatile_reasons(bool on) {
    p->cache.collectVolatileReasons = on;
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
    const control* best = nullptr;
    const auto modal = detail::modal_boundary(*this);
    for (std::size_t i = 0; i < controls.size(); ++i) {
        const auto& c = controls[i];
        if (!detail::within(*this, i, modal) || !c.enabled || !c.bounds.contains(x, y) ||
            !c.clip.contains(x, y))
            continue;
        if (!detail::pointer_target(c) || detail::transparent_tooltip(c))
            continue;
        if (!best || best->layer <= c.layer)
            best = &c;
    }
    return best;
}
}
