#include "Document.hpp"
#include <jsonui/detail/UiReference.hpp>
#include <jsonui/jsonui.hpp>
#include <jsonui/sprite.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#define EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define EXPORT
#endif

namespace {
using namespace jsonui;
context ui;
std::optional<screen> active;
std::shared_ptr<assets> resources;
std::shared_ptr<font_system> fonts = std::make_shared<font_system>();
std::vector<std::filesystem::path> asset_roots;
platform profile = platform::windows_desktop;
float gui_scale = 2;
input_router input;
std::string response;
std::string error;
std::vector<uint8_t> framebuffer;
render_stats last_stats;
value host_data = value::MakeObject();
extent viewport{320, 180};

value array(rect r) {
    auto v = value::MakeArray();
    for (const float x : {r.x, r.y, r.width, r.height})
        v.Push(value(static_cast<double>(x)));
    return v;
}

const char* answer(value result) {
    response = result.Dump();
    return response.c_str();
}

void install_services(screen& target) {
    services svc;
    svc.fonts = fonts;
    svc.textureSize = [](const std::string& name, int& w, int& h) {
        auto asset = resources ? resources->texture(name) : std::nullopt;
        if (!asset || !asset->width || !asset->height)
            return false;
        w = asset->width;
        h = asset->height;
        return true;
    };
    svc.textureBaseSize = [](const std::string& name, int& w, int& h) {
        auto asset = resources ? resources->texture(name) : std::nullopt;
        if (!asset || !asset->metadata.baseW || !asset->metadata.baseH)
            return false;
        w = asset->metadata.baseW;
        h = asset->metadata.baseH;
        return true;
    };
    svc.textureAnimation = [](const std::string& name) {
        auto asset = resources ? resources->texture(name) : std::nullopt;
        return asset ? asset->metadata.animation : std::shared_ptr<const engine::AsepriteAnimation>{};
    };
    svc.textureAsset = [](std::string_view name, std::string_view provider) {
        return resources ? resources->texture(name, provider) : std::nullopt;
    };
    svc.localize = [](const std::string& key) {
        return resources ? resources->localize(key) : key;
    };
    target.set_services(std::move(svc));
    target.set_gui_scale(gui_scale);
}

void reload_fonts() {
    auto next = std::make_shared<font_system>();
    next->load(asset_roots);
    fonts = std::move(next);
}

value parse_object(const char* source) {
    if (!source || std::string_view(source).size() > 2 * 1024 * 1024)
        throw std::invalid_argument("Document is empty or exceeds 2 MiB");
    value doc;
    std::string message;
    if (!value::Parse(source, doc, message))
        throw std::invalid_argument(message);
    if (!doc.IsObject())
        throw std::invalid_argument("Expected a JSON object");
    return doc;
}

void validate_host(const value& bag) {
    for (const auto& [name, data] : bag.ObjectOrEmpty()) {
        if (name.empty())
            throw std::invalid_argument("Host data names cannot be empty");
        if (name.starts_with('#') || name.starts_with('$'))
            continue;
        if (!data.IsArray() || data.ArrayOrEmpty().size() > 16384)
            throw std::invalid_argument("Collection '" + name + "' must be an array of objects");
        for (const auto& row : data.ArrayOrEmpty())
            if (!row.IsObject())
                throw std::invalid_argument("Collection '" + name + "' contains a non-object row");
    }
}

void apply_host(screen& target, const value& next, const value& previous = value::MakeObject()) {
    validate_host(next);
    for (const auto& [name, data] : previous.ObjectOrEmpty()) {
        if (next.Has(name))
            continue;
        if (name.starts_with('#'))
            target.unset(name);
        else if (name.starts_with('$'))
            target.unset_variable(name);
        else
            target.set_collection(name, {});
    }
    for (const auto& [name, data] : next.ObjectOrEmpty()) {
        if (name.starts_with('#'))
            target.set(name, data);
        else if (name.starts_with('$'))
            target.set_variable(name, data);
        else {
            std::vector<bindings> rows;
            rows.reserve(data.ArrayOrEmpty().size());
            for (const auto& row : data.ArrayOrEmpty()) {
                bindings properties;
                for (const auto& [key, item] : row.ObjectOrEmpty())
                    properties.emplace(key, item);
                rows.push_back(std::move(properties));
            }
            target.set_collection(name, std::move(rows));
        }
    }
}

void activate(screen next, value data) {
    install_services(next);
    apply_host(next, data);
    next.fire("screen.entrance");
    next.layout(viewport);
    active.emplace(std::move(next));
    host_data = std::move(data);
    ::input = {};
}

const char* events(const std::vector<input_event>& list) {
    auto notifications = active->apply_input_and_collect(list);
    auto result = value::MakeArray();
    const auto append = [&](const input_event& event) {
        auto v = value::MakeObject();
        v.Set("phase", value(int(event.phase)));
        v.Set("path", value(event.path));
        v.Set("action", value(event.action));
        v.Set("index", value(event.index));
        v.Set("collection", value(event.collection));
        if (!event.text.empty() || event.phase == input_phase::text_submit)
            v.Set("text", value(event.text));
        if (event.phase == input_phase::text_selection)
            v.Set("value", event.data);
        if (event.command >= 0)
            v.Set("command", value(event.command));
        if (!event.property.empty()) {
            v.Set("property", value(event.property));
            v.Set("value", event.data);
        }
        result.Push(std::move(v));
    };
    for (const auto& event : list)
        if (event.phase != input_phase::text_submit)
            append(event);
    for (const auto& event : notifications)
        append(event);
    return answer(std::move(result));
}
}

extern "C" {
EXPORT const char* jsonui_preview_error() {
    return error.c_str();
}

EXPORT const char* jsonui_preview_load(const char* paths) {
    try {
        jsonui::value input;
        if (!jsonui::value::Parse(paths, input, error))
            return nullptr;
        auto read_paths = [](const value& list) {
            if (!list.IsArray())
                throw std::invalid_argument("Expected a list of resource directories");
            std::vector<std::filesystem::path> result;
            for (const auto& v : list.ArrayOrEmpty()) {
                if (!v.IsString())
                    throw std::invalid_argument("Resource directories must be strings");
                result.emplace_back(v.StringOrEmpty());
            }
            return result;
        };
        std::vector<std::filesystem::path> definition_roots, roots;
        if (input.IsArray()) {
            definition_roots = read_paths(input);
            roots = definition_roots;
        } else if (input.IsObject()) {
            const auto* definitions = input.Find("ui");
            const auto* assets = input.Find("assets");
            if (!definitions || !assets)
                throw std::invalid_argument("Expected ui and assets directory lists");
            definition_roots = read_paths(*definitions);
            roots = read_paths(*assets);
        } else {
            throw std::invalid_argument("Expected resource directory lists");
        }
        context next;
        next.set_platform(profile);
        if (!definition_roots.empty())
            next.load_packs(std::move(definition_roots));
        auto next_resources = std::make_shared<jsonui::assets>(roots);
        next_resources->load_language("en_US");
        ui = std::move(next);
        resources = std::move(next_resources);
        asset_roots = std::move(roots);
        reload_fonts();
        if (active)
            active->invalidate();
        auto result = jsonui::value::MakeObject();
        auto definitions = jsonui::value::MakeArray();
        for (const auto& def : ui.definitions())
            definitions.Push(jsonui::value(def));
        auto diagnostics = jsonui::value::MakeArray();
        for (const auto& message : ui.diagnostics())
            diagnostics.Push(jsonui::value(message));
        result.Set("definitions", std::move(definitions));
        result.Set("diagnostics", std::move(diagnostics));
        return answer(std::move(result));
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}

EXPORT int jsonui_preview_create(const char* name) {
    try {
        activate(ui.create(name), host_data);
        return 1;
    } catch (const std::exception& e) {
        error = e.what();
        return 0;
    }
}

EXPORT const char* jsonui_preview_definition(const char* name) {
    try {
        response = ui.definition_document(name).Dump(4);
        return response.c_str();
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}

EXPORT const char* jsonui_preview_compile(const char* source, const char* preferred, const char* bindings,
                                          const char* scope) {
    try {
        auto data = parse_object(bindings);
        validate_host(data);
        auto selection = preview::prepare_document(ui, source ? source : "", scope ? scope : "preview",
                                                   preferred ? preferred : "");
        auto next = ui.create_document(std::move(selection.document), selection.selected);
        activate(std::move(next), std::move(data));
        auto result = value::MakeObject();
        auto choices = value::MakeArray();
        for (const auto& choice : selection.entries)
            choices.Push(value(choice));
        result.Set("selected", value(selection.selected));
        result.Set("namespace", value(selection.name_space));
        result.Set("definitions", std::move(choices));
        return answer(std::move(result));
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}

EXPORT int jsonui_preview_bindings(const char* json) {
    if (!active)
        return 0;
    try {
        auto data = parse_object(json);
        apply_host(*active, data, host_data);
        host_data = std::move(data);
        return 1;
    } catch (const std::exception& e) {
        error = e.what();
        return 0;
    }
}

EXPORT void jsonui_preview_refresh_language() {
    if (resources)
        resources->load_language("en_US");
    if (active)
        active->invalidate();
}

EXPORT void jsonui_preview_invalidate() {
    if (resources)
        resources->invalidate();
    if (active)
        active->invalidate();
}

static const char* preview_frame(float width, float height, double dt, bool detailed) {
    try {
        if (!active)
            return nullptr;
        viewport = {width, height};
        active->update(dt);
        const auto& frame = active->layout(viewport);
        auto reconciled = ::input.reconcile(frame);
        if (!reconciled.empty()) {
            active->apply_input(reconciled);
            active->layout(viewport);
        }
        auto result = value::MakeObject();
        auto commands = value::MakeArray();
        for (const auto& draw : frame.draws) {
            const auto& c = frame.controls[draw.control_index];
            // The CPU renderer consumes the native frame directly. JS only needs
            // unresolved texture names and custom renderer guide rectangles.
            if (!detailed && draw.kind != command_kind::image && draw.kind != command_kind::custom)
                continue;
            const auto* textureRef = draw.kind == command_kind::image ? c.properties.Find("texture") : nullptr;
            const auto texture = textureRef && textureRef->IsString() && resources
                ? resources->texture(textureRef->StringOrEmpty(), texture_file_system(c.properties)) : std::nullopt;
            if (!detailed && draw.kind == command_kind::image && texture)
                continue;
            auto node = value::MakeObject();
            node.Set("kind", value(draw.kind == command_kind::image ? "image" :
                                  draw.kind == command_kind::label ? "label" : "custom"));
            node.Set("path", value(c.path));
            node.Set("bounds", array(c.bounds));
            node.Set("clip", array(c.clip));
            node.Set("alpha", value(double(c.alpha)));
            node.Set("text", value(c.text));
            if (detailed)
                node.Set("properties", c.properties);
            else {
                auto properties = value::MakeObject();
                if (const auto* r = c.properties.Find("renderer"))
                    properties.Set("renderer", *r);
                node.Set("properties", std::move(properties));
            }
            node.Set("enabled", value(c.enabled));
            if (detailed) {
                auto lines = value::MakeArray();
                for (const auto& line : c.lines)
                    lines.Push(value(line));
                node.Set("lines", std::move(lines));
            }
            if (draw.kind == command_kind::image) {
                if (textureRef && textureRef->IsString()) {
                    node.Set("texture", *textureRef);
                    if (texture) {
                        node.Set("file", value(texture->path.generic_string()));
                        if (texture->path.empty())
                            node.Set("archive_texture", value(texture->resource_path));
                        if (detailed) {
                            auto quads = value::MakeArray();
                            for (const auto& quad : sprite_geometry(c, *texture)) {
                                auto q = value::MakeObject();
                                q.Set("dst", array(quad.destination));
                                q.Set("src", array(quad.source));
                                quads.Push(std::move(q));
                            }
                            node.Set("quads", std::move(quads));
                        }
                    }
                }
            }
            commands.Push(std::move(node));
        }
        auto missing = value::MakeArray();
        for (const auto& name : active->report().missingControls)
            missing.Push(value(name));
        result.Set("draws", std::move(commands));
        result.Set("missing", std::move(missing));
        auto unresolved = value::MakeArray();
        for (const auto& name : active->report().unresolvedVariables)
            unresolved.Push(value(name));
        result.Set("unresolved", std::move(unresolved));
        result.Set("control_count", value(int(frame.controls.size())));
        result.Set("animating", value(active->animating()));
        return answer(std::move(result));
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}

EXPORT const char* jsonui_preview_frame(float width, float height, double dt) {
    return preview_frame(width, height, dt, true);
}

EXPORT const char* jsonui_preview_frame_compact(float width, float height, double dt) {
    return preview_frame(width, height, dt, false);
}

EXPORT const char* jsonui_preview_pointer(int phase, int pointer, float x, float y, int touch) {
    if (!active)
        return nullptr;
    if (phase == 0) {
        if (active->set_input_mode(touch ? input_mode::touch : input_mode::keyboard_mouse))
            events(::input.leave());
    }
    const auto& scene = active->layout(viewport);
    if (phase == 0)
        return events(::input.press(scene, pointer, x, y));
    if (phase == 1)
        return events(::input.release(scene, pointer, x, y));
    if (phase == 2)
        return events(::input.cancel(pointer));
    if (phase == 3)
        return events(::input.move(scene, pointer, x, y));
    if (phase == 4)
        return events(::input.leave());
    return "[]";
}

// A controller/keyboard button id such as "button.menu_exit", routed through button_mappings.
EXPORT const char* jsonui_preview_button(const char* id, int down) {
    if (!active || !id)
        return nullptr;
    return events(::input.button(active->layout(viewport), id, down != 0));
}

EXPORT const char* jsonui_preview_key(int key) {
    if (!active)
        return nullptr;
    const auto& scene = active->layout(viewport);
    if (key == 6)
        return events(::input.activate(scene));
    if (key == 7)
        return events(::input.backspace(scene));
    if (key >= 0 && key <= 5)
        return events(::input.navigate(scene, static_cast<focus_direction>(key)));
    return "[]";
}

EXPORT const char* jsonui_preview_text(const char* text) {
    if (!active || !text)
        return "[]";
    return events(::input.text(active->layout(viewport), text));
}

EXPORT int jsonui_preview_text_focus() {
    return active && !::input.editing().empty();
}

static const char* preview_scroll(float x, float y, float horizontal, float vertical) {
    if (!active)
        return nullptr;
    const auto& scene = active->layout(viewport);
    auto list = horizontal == 0.f ? ::input.wheel(scene, x, y, -vertical)
                                  : ::input.scroll(scene, x, y, horizontal, vertical);
    if (horizontal != 0.f)
        for (auto& event : list) {
            const auto control = std::ranges::find(scene.controls, event.path, &jsonui::control::path);
            const auto* setting =
                control == scene.controls.end() ? nullptr : control->properties.Find("scroll_speed");
            const float configured = setting ? static_cast<float>(setting->NumberOr(16)) : 16.f;
            event.wheel *= std::isfinite(configured) ? std::clamp(configured, 0.f, 65536.f) : 16.f;
        }
    return events(list);
}

EXPORT const char* jsonui_preview_scroll(float x, float y, float amount) {
    return preview_scroll(x, y, 0, amount);
}

EXPORT const char* jsonui_preview_scroll_axes(float x, float y, float horizontal, float vertical) {
    return preview_scroll(x, y, horizontal, vertical);
}

EXPORT const char* jsonui_preview_edit_key(int key, int extend) {
    if (!active || key < 0 || key > static_cast<int>(edit_key::submit))
        return "[]";
    const auto& scene = active->layout(viewport);
    return events(::input.key(scene, static_cast<edit_key>(key), extend != 0));
}

EXPORT int jsonui_preview_editing() {
    return active && !::input.editing().empty();
}

EXPORT const char* jsonui_preview_edit_deselect() {
    if (!active)
        return "[]";
    return events(::input.select_edit(active->layout(viewport), false));
}

// Text currently selected in the active edit box (for copy/cut).
EXPORT const char* jsonui_preview_selection() {
    response.clear();
    if (!active || ::input.editing().empty())
        return response.c_str();
    for (const auto& c : active->layout(viewport).controls) {
        if (c.path != ::input.editing())
            continue;
        const auto* text = c.property_bag.Find("#edit_text");
        const auto* caret = c.property_bag.Find("#edit_caret");
        const auto* anchor = c.property_bag.Find("#edit_anchor");
        if (!text || !caret || !anchor)
            break;
        const auto& s = text->StringOrEmpty();
        const auto a = std::min<std::size_t>(
            s.size(), static_cast<std::size_t>(std::max<long long>(0, caret->IntegerOr())));
        const auto b = std::min<std::size_t>(
            s.size(), static_cast<std::size_t>(std::max<long long>(0, anchor->IntegerOr())));
        response = s.substr(std::min(a, b), std::max(a, b) - std::min(a, b));
        break;
    }
    return response.c_str();
}

EXPORT int jsonui_preview_platform(const char* name) {
    platform next;
    if (!name || !parse_platform(name, next))
        return 0;
    profile = next;
    ui.set_platform(profile);
    return 1;
}

EXPORT const char* jsonui_preview_reload_fonts() {
    reload_fonts();
    if (active)
        install_services(*active); // font metrics changed; texture caches did not
    response = fonts->description();
    return response.c_str();
}

EXPORT const char* jsonui_preview_font_faces() {
    auto names = value::MakeArray();
    for (auto& name : fonts->faces())
        names.Push(value(std::move(name)));
    return answer(std::move(names));
}

EXPORT const char* jsonui_preview_font_description() {
    response = fonts->description();
    return response.c_str();
}

// Rasterizes the current frame into an RGBA buffer of width × height pixels.
// scale is physical pixels per GUI unit; returns a pointer into WebAssembly memory or 0.
EXPORT uint8_t* jsonui_preview_render(unsigned width, unsigned height, float scale, double time, int guides) {
    try {
        if (!active || !width || !height || width > 8192 || height > 8192 || !(scale > 0))
            return nullptr;
        const auto& scene = active->layout(viewport);
        framebuffer.resize(std::size_t(width) * height * 4);
        image target;
        target.width = static_cast<int>(width);
        target.height = static_cast<int>(height);
        target.rgba.swap(framebuffer);
        // One renderer per asset set, so custom renderers keep their state (GIF clocks, bubbles...).
        static std::shared_ptr<assets> owner;
        static std::shared_ptr<font_system> fontOwner;
        static std::optional<renderer> painter;
        if (!painter || owner != resources || fontOwner != fonts) {
            painter.emplace(resources, fonts);
            owner = resources;
            fontOwner = fonts;
        }
        auto& r = *painter;
        static const hud_state hud = [] {
            hud_state state;
            state.health = 20;
            state.armor = 10;
            state.food = 18;
            state.player_name = "Steve";
            state.splashes = {"JSON UI!"};
            return state;
        }();
        render_options options;
        options.clear = 0xff2d2623u;
        options.hud = &hud;
        options.gui_scale = scale;
        options.time = time;
        options.custom_placeholders = guides != 0;
        std::vector<presented_sprite> presented;
        if (active->waiting_for_sprite_presentation())
            options.presented_sprites = &presented;
        r.render_into(target, scene, options);
        if (!presented.empty())
            active->notify_sprites_rendered(scene.revision, presented);
        framebuffer.swap(target.rgba);
        last_stats = r.stats();
        return framebuffer.data();
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}

EXPORT const char* jsonui_preview_render_stats() {
    auto v = value::MakeObject();
    v.Set("images", value(static_cast<long long>(last_stats.images)));
    v.Set("labels", value(static_cast<long long>(last_stats.labels)));
    v.Set("glyphs", value(static_cast<long long>(last_stats.glyphs)));
    v.Set("customs", value(static_cast<long long>(last_stats.customs)));
    v.Set("missing", value(static_cast<long long>(last_stats.missing_textures)));
    return answer(std::move(v));
}

EXPORT void jsonui_preview_set_scale(float scale) {
    if (scale > 0 && std::isfinite(scale)) {
        gui_scale = scale;
        if (active)
            active->set_gui_scale(scale);
    }
}
}

int main() {
    return 0;
}
