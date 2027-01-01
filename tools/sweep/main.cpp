// jsonui-sweep [--one SCREEN ROUTE] BASE [OVERLAY [TITLE_FILE]]   emits one TSV per pack to stdout.
#include "../common/scenario.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <jsonui/jsonui.hpp>
#include <map>
#include <optional>
#include <set>
using namespace jsonui;

namespace {
using Clock = std::chrono::steady_clock;

template <class F> double timed(F work) {
    const auto begin = Clock::now();
    work();
    return std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
}

struct Def {
    std::string base, type;
};

using Index = std::map<std::string, Def>;

Index indexOf(context& ctx) {
    Index result;
    for (const auto& key : ctx.definitions()) {
        auto doc = ctx.definition_document(key);
        for (const auto& [name, obj] : doc.ObjectOrEmpty()) {
            if (name == "namespace")
                continue;
            auto pos = name.find('@');
            std::string parent = pos == name.npos ? "" : name.substr(pos + 1);
            if (!parent.empty() && !parent.contains('.'))
                parent = key.substr(0, key.find('.') + 1) + parent;
            auto t = obj.Find("type");
            result[key] = {parent, t ? t->StringOrEmpty() : ""};
        }
    }
    return result;
}

bool isScreen(const Index& index, std::string ref) {
    for (int depth = 0; depth < 64; ++depth) {
        auto it = index.find(ref);
        if (it == index.end())
            break;
        if (!it->second.type.empty())
            return it->second.type == "screen";
        ref = it->second.base;
    }
    return false;
}

void flags(const value& obj, std::set<std::string>& out) {
    for (const auto& [key, v] : obj.ObjectOrEmpty()) {
        if (key == "$form_flag" && v.IsString() && v.StringOrEmpty().starts_with('&'))
            out.insert(v.StringOrEmpty());
        flags(v, out);
    }
    for (const auto& v : obj.ArrayOrEmpty())
        flags(v, out);
}
}

int main(int argc, char** argv) {
    // Run a single case in a fresh process, without discovering the
    // other screens first or retaining any shared pack documents.
    const bool single = argc >= 5 && std::string_view(argv[1]) == "--one";
    std::set<std::pair<std::string, std::string>> cases;
    if (single) {
        cases.emplace(argv[2], argv[3]);
        argc -= 3;
        argv += 3;
    }
    if (argc < 2 || argc > 4)
        return 2;
    const auto start = Clock::now();
    context ctx;
    std::vector<std::filesystem::path> roots{argv[1]};
    std::set<std::string> spaces;
    if (argc >= 3) {
        roots.insert(roots.begin(), argv[2]);
    }
    if (argc >= 3 && !single) {
        context overlay;
        overlay.load_ui_directories({std::filesystem::path(argv[2]) / "ui"});
        for (auto& key : overlay.definitions())
            spaces.insert(key.substr(0, key.find('.')));
        // An overlay can patch a vanilla file without declaring a namespace.
        const auto ui = std::filesystem::path(argv[2]) / "ui";
        for (const auto& entry : std::filesystem::recursive_directory_iterator(ui)) {
            if (!entry.is_regular_file() || entry.path().extension() != ".json")
                continue;
            auto rel = entry.path().lexically_relative(ui);
            std::ifstream file(roots.back() / "ui" / rel);
            if (!file)
                continue;
            std::string bytes{std::istreambuf_iterator<char>(file), {}}, error;
            value doc;
            if (value::Parse(bytes, doc, error))
                if (auto ns = doc.Find("namespace"))
                    spaces.insert(ns->StringOrEmpty());
            if (rel == "scoreboards.json")
                spaces.insert("hud");
        }
    }
    double load = timed([&] {
        if (!ctx.load_packs(roots))
            throw std::runtime_error("Cannot load UI packs");
    });
    const std::string form = "server_form.third_party_server_screen";
    if (!single) {
        auto index = indexOf(ctx);
        for (auto& [key, def] : index) {
            auto ns = key.substr(0, key.find('.'));
            if ((argc == 2 || spaces.contains(ns) || key == "hud.hud_screen") && isScreen(index, key))
                cases.emplace(key, key == form ? "Menu" : "-");
            if (key == "chest.small_chest_screen" || key == "chest.large_chest_screen") {
                const auto text = ctx.definition_document(key).Dump();
                for (auto pos = text.find("cc_custom*"); pos != text.npos;
                     pos = text.find("cc_custom*", pos + 10)) {
                    auto end = text.find_first_not_of("abcdefghijklmnopqrstuvwxyz_0123456789", pos + 10);
                    if (end > pos + 10)
                        cases.emplace(key, text.substr(pos, end - pos));
                }
            }
            if (key == "server_form.cubecraft_form_options") {
                std::set<std::string> all;
                flags(ctx.definition_document(key), all);
                for (auto& flag : all)
                    cases.emplace(form, flag);
            }
        }
        if (argc == 4) {
            cases.clear();
            std::ifstream input(argv[3]);
            if (!input)
                return 2;
            for (std::string title; std::getline(input, title);) {
                if (title.ends_with('\r'))
                    title.pop_back();
                if (!title.empty() && !title.contains('\t'))
                    cases.emplace(form, title);
            }
            if (cases.empty())
                return 2;
        }
    }
    renderer painter(ctx.resources(), ctx.fonts());
    render_options options;
    options.gui_scale = 2;
    hud_state hud;
    hud.health = 15;
    options.hud = &hud;
    image target;
    target.width = 1280;
    target.height = 720;
    target.rgba.resize(1280 * 720 * 4);
    std::puts(
        "screen\troute\tload_ms\tfirst_ms\tfirst_paint_ms\tupdate_ms\tcached_ms\traster_"
        "ms\tcontrols\tdraws\tmissing\tinvalid\tunresolved\tmissing_textures\tpixel_hash\tprocess_cold_ms");
    int failures = 0;
    for (auto& [key, route] : cases) {
        try {
            std::optional<screen> s;
            const frame* f = nullptr;
            double first = timed([&] {
                bindings vars;
                if (key.starts_with("chest."))
                    vars["$container_title"] = value(route == "-" ? std::string("Chest") : route);
                s.emplace(ctx.create(key, std::move(vars)));
                s->set_gui_scale(2);
                if (key == form) {
                    jsonui_tools::scenario data;
                    data.form_title = argc == 4 ? route : route + " Menu";
                    data.form_buttons = route == "&game_selector" ? 45 : 12;
                    data.apply(*s, 0);
                }
                s->fire("screen.entrance");
                f = &s->layout({640, 360});
            });
            options.time = 0;
            const double firstPaint = timed([&] {
                std::fill(target.rgba.begin(), target.rgba.end(), 0);
                painter.render_into(target, *f, options);
            });
            const double cold =
                single ? std::chrono::duration<double, std::milli>(Clock::now() - start).count() : 0;
            double update = timed([&] {
                s->update(1.f / 60);
                f = &s->layout({640, 360});
            });
            s->update(1.f);
            f = &s->layout({640, 360});
            double idle = timed([&] {
                              for (int i = 0; i < 100; i++)
                                  f = &s->layout({640, 360});
                          }) /
                          100;
            std::fill(target.rgba.begin(), target.rgba.end(), 0);
            options.time = 1 + 1. / 60;
            double raster = timed([&] {
                painter.render_into(target, *f, options);
            });
            unsigned long long hash = 14695981039346656037ull;
            for (auto b : target.rgba)
                hash = (hash ^ b) * 1099511628211ull;
            auto& r = s->report();
            std::printf(
                "%s\t%s\t%.4f\t%.6f\t%.6f\t%.6f\t%.6f\t%.6f\t%zu\t%zu\t%zu\t%zu\t%zu\t%zu\t%016llx\t%.6f\n",
                key.c_str(), route.c_str(), load, first, firstPaint, update, idle, raster, f->controls.size(),
                f->draws.size(), r.missingControls.size(), r.invalidControls.size(),
                r.unresolvedVariables.size(), painter.stats().missing_textures, hash, cold);
            std::fflush(stdout);
        } catch (const std::exception& e) {
            ++failures;
            std::fprintf(stderr, "%s %s %s\n", key.c_str(), route.c_str(), e.what());
        }
    }
    return failures ? 1 : 0;
}
