// jsonui-render: lay out a screen and rasterize it to PNG with the CPU reference renderer.
#include <jsonui/jsonui.hpp>

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {
void applyForm(jsonui::screen& screen, const std::string& file) {
    std::ifstream in(file);
    if (!in)
        throw std::runtime_error("cannot read " + file);
    std::string bytes{std::istreambuf_iterator<char>(in), {}}, error;
    jsonui::value doc;
    if (!jsonui::value::Parse(bytes, doc, error))
        throw std::runtime_error(error);
    const auto* globals = doc.Find("bindings");
    const auto* collections = doc.Find("collections");
    const auto* buttons = collections ? collections->Find("form_buttons") : nullptr;
    if (!globals || !globals->IsObject() || !buttons || !buttons->IsArray())
        throw std::invalid_argument("expected bindings and collections.form_buttons");
    jsonui::factory_item root;
    root.id = "long_form";
    for (const auto& [key, value] : globals->ObjectOrEmpty()) {
        screen.set(key, value);
        if (key == "#title_text" || key == "#form_text")
            root.properties.insert_or_assign(key, value);
    }
    screen.set_factory("server_form_factory", {root});
    std::vector<jsonui::factory_item> items;
    std::vector<jsonui::bindings> rows;
    for (const auto& row : buttons->ArrayOrEmpty()) {
        if (!row.IsObject())
            throw std::invalid_argument("expected a button object");
        auto& item = items.emplace_back();
        item.id = "button";
        item.collection = "form_buttons";
        item.index = static_cast<int>(rows.size());
        rows.emplace_back(row.ObjectOrEmpty().begin(), row.ObjectOrEmpty().end());
    }
    screen.set_factory("buttons", std::move(items));
    screen.set_collection("form_buttons", std::move(rows));
}

void usage() {
    std::cerr
        << "Usage: jsonui-render [options] namespace.control output.png\n"
           "  --pack DIR           resource pack root containing ui/ (repeatable, highest priority first)\n"
           "  --assets DIR         extra texture/font/text root (repeatable, highest priority first)\n"
           "  --size W H           viewport in GUI units (default 320 180)\n"
           "  --scale N            physical pixels per GUI unit (default 2)\n"
           "  --platform NAME      windows_desktop, windows_gamepad, pocket_phone, pocket_tablet, xbox,\n"
           "                       playstation, switch, education (default windows_desktop)\n"
           "  --set NAME=JSON      global binding (#name) or screen variable ($name)\n"
           "  --form-fixture FILE  long form with bindings and collections.form_buttons\n"
           "  --time SECONDS       advance animations before rendering\n"
           "  --fire EVENT         fire an animation event (repeatable)\n"
           "  --background RRGGBB  opaque background colour\n"
           "  --locale CODE        language (default en_US)\n";
}

float number(const char* text) {
    char* end = nullptr;
    const float out = std::strtof(text, &end);
    if (end == text || *end)
        throw std::invalid_argument(std::string("expected a number: ") + text);
    return out;
}
}

int main(int argc, char** argv) {
    try {
        std::vector<std::filesystem::path> packs, extra;
        std::vector<std::pair<std::string, jsonui::value>> sets;
        std::vector<std::string> positional, fires;
        float width = 320, height = 180, scale = 2, time = 0;
        std::uint32_t background = 0;
        std::string fixture;
        std::string locale = "en_US";
        jsonui::platform profile = jsonui::platform::windows_desktop;
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg(argv[i]);
            const auto need = [&](int n) {
                if (i + n >= argc)
                    throw std::invalid_argument("missing value for " + std::string(arg));
            };
            if (arg == "--pack") {
                need(1);
                packs.emplace_back(argv[++i]);
            } else if (arg == "--form-fixture") {
                need(1);
                fixture = argv[++i];
            } else if (arg == "--assets") {
                need(1);
                extra.emplace_back(argv[++i]);
            } else if (arg == "--size") {
                need(2);
                width = number(argv[++i]);
                height = number(argv[++i]);
            } else if (arg == "--scale") {
                need(1);
                scale = number(argv[++i]);
            } else if (arg == "--time") {
                need(1);
                time = number(argv[++i]);
            } else if (arg == "--fire") {
                need(1);
                fires.emplace_back(argv[++i]);
            } else if (arg == "--locale") {
                need(1);
                locale = argv[++i];
            } else if (arg == "--platform") {
                need(1);
                if (!jsonui::parse_platform(argv[++i], profile))
                    throw std::invalid_argument("unknown platform");
            } else if (arg == "--background") {
                need(1);
                const auto rgb = std::stoul(argv[++i], nullptr, 16);
                background = 0xff000000u | ((rgb >> 16) & 255) | (rgb & 0xff00) | ((rgb & 255) << 16);
            } else if (arg == "--set") {
                need(1);
                const std::string spec(argv[++i]);
                const auto eq = spec.find('=');
                if (eq == std::string::npos)
                    throw std::invalid_argument("--set expects NAME=JSON");
                jsonui::value v;
                std::string error;
                if (!jsonui::value::Parse(spec.substr(eq + 1), v, error))
                    v = jsonui::value(spec.substr(eq + 1));
                sets.emplace_back(spec.substr(0, eq), std::move(v));
            } else if (arg == "-h" || arg == "--help") {
                usage();
                return 0;
            } else
                positional.emplace_back(arg);
        }
        if (positional.size() != 2 || packs.empty()) {
            usage();
            return 2;
        }
        jsonui::context ctx;
        ctx.set_platform(profile);
        ctx.set_locale(locale);
        if (!ctx.load_packs(packs)) {
            for (const auto& d : ctx.diagnostics())
                std::cerr << d << '\n';
            return 1;
        }
        auto roots = extra;
        roots.insert(roots.end(), packs.begin(), packs.end());
        ctx.set_asset_roots(roots);
        auto screen = ctx.create(positional[0]);
        screen.set_gui_scale(scale);
        if (!fixture.empty())
            applyForm(screen, fixture);
        for (auto& [name, v] : sets) {
            if (name.starts_with('$'))
                screen.set_variable(name, std::move(v));
            else
                screen.set(name, std::move(v));
        }
        screen.fire("screen.entrance");
        for (const auto& e : fires)
            screen.fire(e);
        jsonui::renderer r(ctx.resources(), ctx.fonts());
        // A healthy survival player with some armour, slightly hungry, for the HUD renderers.
        jsonui::hud_state hud;
        hud.health = 15;
        hud.armor = 9;
        hud.food = 17;
        hud.player_name = "Steve";
        hud.splashes = {"Also try JSON UI!"};
        jsonui::render_options options;
        options.gui_scale = scale;
        options.hud = &hud;
        options.clear = background;
        const auto present = [&] {
            const auto& scene = screen.layout({width, height});
            if (!screen.waiting_for_sprite_presentation())
                return;
            std::vector<jsonui::presented_sprite> presented;
            auto presentation = options;
            presentation.presented_sprites = &presented;
            r.render(scene, presentation);
            screen.notify_sprites_rendered(scene.revision, presented);
        };
        present();
        for (float t = 0; t < time; t += 1.f / 60.f) {
            screen.update(std::min(1.f / 60.f, time - t));
            present();
        }
        const auto& frame = screen.layout({width, height});
        options.time = time;
        const auto img = r.render(frame, options);
        if (!jsonui::save_png(positional[1], img)) {
            std::cerr << "could not write " << positional[1] << '\n';
            return 1;
        }
        const auto& s = r.stats();
        std::cerr << frame.controls.size() << " controls, " << s.images << " images, " << s.labels
                  << " labels, " << s.glyphs << " glyphs, " << s.missing_textures << " missing textures; "
                  << ctx.fonts()->description() << '\n';
        for (const auto& m : screen.report().missingControls)
            std::cerr << "missing control: " << m << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
