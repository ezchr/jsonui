#include "Presenter.hpp"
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

EM_JS(float, measure_text, (const char* text, float scale, int font), {
    return Module.measureUiText ? Module.measureUiText(UTF8ToString(text), scale, font)
                                : UTF8ToString(text).length * 6 * scale;
});

EM_JS(int, font_available, (int font),
      { return Module.isUiFontAvailable ? Module.isUiFontAvailable(font) : 1; });

EM_JS(int, copy_pixels, (uint8_t* destination, size_t size), {
    if (!Module.copyUiPixels)
        return 0;
    return Module.copyUiPixels(HEAPU8.subarray(destination, destination + size)) ? 1 : 0;
});
#else
#define EXPORT

float measure_text(const char* text, float scale, int) {
    return std::char_traits<char>::length(text) * 6 * scale;
}

int font_available(int) {
    return 1;
}

int copy_pixels(uint8_t*, size_t) {
    return 0;
}
#endif

namespace {
using namespace jsonui;
context ui;
std::optional<screen> active;
std::unique_ptr<assets> resources;
std::unique_ptr<preview::Presenter> presenter;
input_router input;
std::string response;
std::string error;
std::string texture_bytes;
std::vector<uint8_t> framebuffer;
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
    svc.resolveFont = [](font_kind font) {
        return font_available(int(font)) ? font : font_kind::Bitmap;
    };
    svc.textWidth = [](const std::string& text, float scale, font_kind font) {
        return measure_text(text.c_str(), scale, int(font));
    };
    svc.lineHeight = [](float scale, font_kind font) {
        return (font == font_kind::Ten ? 11.f : jsonui::engine::DefaultLineHeight(font)) * scale;
    };
    svc.textureAsset = [](std::string_view name, std::string_view file_system) {
        return resources ? resources->texture(name, file_system) : std::nullopt;
    };
    svc.localize = [](const std::string& key) {
        return resources ? resources->localize(key) : key;
    };
    target.set_services(std::move(svc));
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
    for (const auto& [name, data] : bag.object) {
        if (name.empty())
            throw std::invalid_argument("Host data names cannot be empty");
        if (name.starts_with('#') || name.starts_with('$'))
            continue;
        if (!data.IsArray() || data.array.size() > 16384)
            throw std::invalid_argument("Collection '" + name + "' must be an array of objects");
        for (const auto& row : data.array)
            if (!row.IsObject())
                throw std::invalid_argument("Collection '" + name + "' contains a non-object row");
    }
}

void apply_host(screen& target, const value& next, const value& previous = value::MakeObject()) {
    validate_host(next);
    for (const auto& [name, data] : previous.object) {
        if (next.Has(name))
            continue;
        if (name.starts_with('#'))
            target.unset(name);
        else if (name.starts_with('$'))
            target.unset_variable(name);
        else
            target.set_collection(name, {});
    }
    for (const auto& [name, data] : next.object) {
        if (name.starts_with('#'))
            target.set(name, data);
        else if (name.starts_with('$'))
            target.set_variable(name, data);
        else {
            std::vector<bindings> rows;
            rows.reserve(data.array.size());
            for (const auto& row : data.array) {
                bindings properties;
                for (const auto& [key, item] : row.object)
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
    const auto notifications = active->apply_input_and_collect(list);
    auto result = value::MakeArray();
    const auto append = [&](const input_event& event) {
        auto v = value::MakeObject();
        v.Set("phase", value(int(event.phase)));
        v.Set("path", value(event.path));
        v.Set("action", value(event.action));
        v.Set("index", value(event.index));
        v.Set("collection", value(event.collection));
        if (event.phase == input_phase::text_submit)
            v.Set("text", value(event.text));
        if (!event.source_button.empty()) {
            v.Set("source_button", value(event.source_button));
            v.Set("handle_select", value(event.handle_select));
            v.Set("handle_deselect", value(event.handle_deselect));
            v.Set("interacted", value(event.interacted));
        }
        if (!event.property.empty()) {
            v.Set("property", value(event.property));
            v.Set("value", event.data);
        }
        result.Push(std::move(v));
    };
    std::ranges::for_each(list, append);
    std::ranges::for_each(notifications, append);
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
            for (const auto& v : list.array) {
                if (!v.IsString())
                    throw std::invalid_argument("Resource directories must be strings");
                result.emplace_back(v.string);
            }
            return result;
        };
        std::vector<std::filesystem::path> definition_roots, asset_roots;
        texture_mounts texture_roots;
        if (input.IsArray()) {
            definition_roots = read_paths(input);
            asset_roots = definition_roots;
        } else if (input.IsObject()) {
            const auto* definitions = input.Find("ui");
            const auto* assets = input.Find("assets");
            if (!definitions || !assets)
                throw std::invalid_argument("Expected ui and assets directory lists");
            definition_roots = read_paths(*definitions);
            asset_roots = read_paths(*assets);
            if (const auto* mounts = input.Find("texture_mounts")) {
                if (!mounts->IsObject())
                    throw std::invalid_argument("Expected texture mounts by file-system name");
                for (const auto& [file_system, paths] : mounts->object)
                    texture_roots.insert_or_assign(file_system, read_paths(paths));
            }
        } else {
            throw std::invalid_argument("Expected resource directory lists");
        }
        context next;
        if (!definition_roots.empty())
            next.load_packs(std::move(definition_roots));
        auto next_resources =
            std::make_unique<jsonui::assets>(std::move(asset_roots), std::move(texture_roots));
        next_resources->load_language("en_US");
        ui = std::move(next);
        resources = std::move(next_resources);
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

EXPORT const char* jsonui_preview_compile(const char* source, const char* preferred, const char* bindings) {
    try {
        auto doc = parse_object(source);
        auto data = parse_object(bindings);
        validate_host(data);
        if (!doc.Has("namespace") && (doc.Has("type") || doc.Has("controls"))) {
            auto wrapped = value::MakeObject();
            wrapped.Set("namespace", value("preview"));
            wrapped.Set("main", std::move(doc));
            doc = std::move(wrapped);
        }
        const auto* space = doc.Find("namespace");
        if (!space || !space->IsString() || space->string.empty() || space->string.contains('.'))
            throw std::invalid_argument("Add a nonempty namespace, or paste a single control object");
        auto choices = value::MakeArray();
        std::string selected, first_screen;
        for (const auto& [key, def] : doc.object) {
            if (key == "namespace" || !def.IsObject())
                continue;
            const auto name = engine::reference::SplitName(key);
            if (name.empty() || name.contains('/') || name.starts_with('$'))
                continue;
            const auto* type = def.Find("type");
            const auto* anim = def.Find("anim_type");
            if (anim && !type)
                continue;
            const auto full = space->string + "." + name;
            choices.Push(value(full));
            if (selected.empty())
                selected = full;
            if (type && type->StringOr("") == "screen" && first_screen.empty())
                first_screen = full;
        }
        if (selected.empty())
            throw std::invalid_argument("No controls found in the document");
        if (!first_screen.empty())
            selected = first_screen;
        for (const auto& choice : choices.array)
            if (preferred && choice.string == preferred)
                selected = choice.string;
        activate(ui.create_document(std::move(doc), selected), std::move(data));
        auto result = value::MakeObject();
        result.Set("selected", value(selected));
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

EXPORT size_t jsonui_preview_read_texture(const char* resource_path, const char* file_system) {
    texture_bytes.clear();
    try {
        if (!resources || !resource_path)
            return 0;
        const auto extension = std::filesystem::path(resource_path).extension();
        const std::string_view path(resource_path);
        const bool bitmap_metadata = path == "font/default8.json" || path == "font/ascii.json";
        if (extension != ".png" && extension != ".tga" && !bitmap_metadata)
            return 0;
        if (auto bytes = resources->read(resource_path, file_system ? std::string_view(file_system)
                                                                    : default_texture_file_system))
            texture_bytes = std::move(*bytes);
        return texture_bytes.size();
    } catch (const std::exception& e) {
        error = e.what();
        return 0;
    }
}

EXPORT const char* jsonui_preview_texture_data() {
    return texture_bytes.empty() ? nullptr : texture_bytes.data();
}

EXPORT const char* jsonui_preview_frame(float width, float height, double dt, float gui_scale) {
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
            auto node = value::MakeObject();
            node.Set("kind", value(c.type));
            node.Set("path", value(c.path));
            node.Set("bounds", array(c.bounds));
            node.Set("clip", array(c.clip));
            node.Set("alpha", value(double(c.alpha)));
            node.Set("text", value(c.text));
            if (draw.kind == command_kind::label)
                node.Set("font", value(static_cast<int>(c.font)));
            node.Set("properties", c.properties);
            node.Set("enabled", value(c.enabled));
            auto lines = value::MakeArray();
            for (const auto& line : c.lines)
                lines.Push(value(line));
            node.Set("lines", std::move(lines));
            if (draw.kind == command_kind::image) {
                node.Set("control_index", value(static_cast<double>(draw.control_index)));
                if (const auto* ref = c.properties.Find("texture"); ref && ref->IsString()) {
                    const auto file_system = texture_file_system(c.properties);
                    node.Set("texture", *ref);
                    if (file_system != default_texture_file_system)
                        node.Set("texture_provider", value(std::string(file_system)));
                    if (auto tex = resources ? resources->texture(ref->string, file_system) : std::nullopt) {
                        if (tex->path.empty())
                            node.Set("archive_texture", value(tex->resource_path));
                        else
                            node.Set("file", value(tex->path.generic_string()));
                        auto quads = value::MakeArray();
                        for (const auto& quad : sprite_geometry(c, *tex, gui_scale)) {
                            auto q = value::MakeObject();
                            q.Set("dst", array(quad.destination));
                            q.Set("src", array(quad.source));
                            quads.Push(std::move(q));
                        }
                        node.Set("quads", std::move(quads));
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
        auto invalid = value::MakeArray();
        for (const auto& message : active->report().invalidControls)
            invalid.Push(value(message));
        result.Set("invalid", std::move(invalid));
        auto unresolved = value::MakeArray();
        for (const auto& name : active->report().unresolvedVariables)
            unresolved.Push(value(name));
        result.Set("unresolved", std::move(unresolved));
        result.Set("control_count", value(int(frame.controls.size())));
        result.Set("animating", value(active->animating()));
        result.Set("revision", value(static_cast<double>(frame.revision)));
        result.Set("waiting_for_sprite", value(active->waiting_for_sprite_presentation()));
        auto clip_events = value::MakeArray();
        const auto clip_notifications = active->take_clip_notifications();
        for (const auto& event : clip_notifications.events) {
            auto item = value::MakeObject();
            item.Set("name", value(event.name));
            item.Set("path", value(event.control_path));
            item.Set("collection", value(event.collection));
            item.Set("index", value(event.index));
            item.Set("clipped", value(event.clipped));
            clip_events.Push(std::move(item));
        }
        result.Set("clip_events", std::move(clip_events));
        result.Set("clip_events_dropped", value(clip_notifications.dropped));
        return answer(std::move(result));
    } catch (const std::exception& e) {
        error = e.what();
        return nullptr;
    }
}

EXPORT int jsonui_preview_sprites_rendered(unsigned revision, const char* indices) {
    if (!active || !indices)
        return 0;
    try {
        value submitted;
        std::string message;
        if (!value::Parse(indices, submitted, message) || !submitted.IsArray())
            return 0;
        std::vector<presented_sprite> sprites;
        for (const auto& entry : submitted.array) {
            const auto index = entry.NumberOr(-1);
            if (index >= 0 && index < 100000 && std::floor(index) == index)
                sprites.push_back({static_cast<std::size_t>(index)});
        }
        return active->notify_sprites_rendered(revision, sprites);
    } catch (const std::exception& e) {
        error = e.what();
        return 0;
    }
}

EXPORT int jsonui_preview_input_mode(int touch) {
    if (!active)
        return 0;
    const bool changed = active->set_input_mode(touch ? input_mode::touch : input_mode::keyboard_mouse);
    if (changed)
        active->set("#gesture_control_enabled", value(touch != 0));
    return changed;
}

EXPORT const char* jsonui_preview_pointer(int phase, int pointer, float x, float y) {
    if (!active)
        return nullptr;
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

EXPORT const char* jsonui_preview_key(int key) {
    if (!active)
        return nullptr;
    const auto& scene = active->layout(viewport);
    if (key == 6)
        return events(::input.activate(scene));
    if (key == 7)
        return events(::input.backspace(scene));
    if (key == 8)
        return events(::input.enter(scene));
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
    if (!active)
        return 0;
    for (const auto& control : active->layout(viewport).controls) {
        if (control.path == ::input.focused())
            return control.type == "edit_box";
    }
    return 0;
}

EXPORT const char* jsonui_preview_scroll(float x, float y, float horizontal, float vertical) {
    if (!active)
        return nullptr;
    return events(::input.scroll(active->layout(viewport), x, y, horizontal, vertical));
}

EXPORT int jsonui_preview_present(unsigned w, unsigned h) {
    try {
        if (!w || !h || w > 4096 || h > 4096)
            return 0;
        framebuffer.resize(size_t(w) * h * 4);
        if (!copy_pixels(framebuffer.data(), framebuffer.size()))
            return 0;
        if (!presenter)
            presenter = std::make_unique<preview::Presenter>();
        return presenter->present(w, h, framebuffer);
    } catch (const std::exception& e) {
        error = e.what();
        return 0;
    }
}
}

int main() {
    return 0;
}
