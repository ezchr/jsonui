// jsonui-formbench: a server form evaluated the way a game client hosts it at the engine level
// (UiLibrary + BuildTree + EvaluationCache), to measure the first-open cost and idle frames.
//
//   jsonui-formbench [--anim-tree] [--title T] [--buttons N] [--frames N] UI_DIR...
//
// UI_DIRs are listed highest priority first (server pack ui/, then vanilla ui/). --anim-tree
// resolves animation references by compiling a tree per reference (as some hosts do) instead of
// reading the definition.
#include <jsonui/detail/JsonUi.hpp>
#include <jsonui/detail/UiLayout.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

using namespace jsonui;
using namespace jsonui::engine;

namespace {
using Clock = std::chrono::steady_clock;
double since(Clock::time_point t) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}

struct FormData final : UiData {
    std::string title, content;
    int buttons = 12;

    bool Global(const std::string& name, json::Value& out) const override {
        if (name == "#form_button_length" || name == "#form_button_contents") {
            out = json::Value(static_cast<double>(buttons));
            return true;
        }
        if (name == "#title_text") {
            out = json::Value(title);
            return true;
        }
        if (name == "#form_text") {
            out = json::Value(content);
            return true;
        }
        if (name == "#submit_button_visible" || name == "#close_button_visible") {
            out = json::Value(true);
            return true;
        }
        if (name == "#is_using_gamepad") {
            out = json::Value(false);
            return true;
        }
        return false;
    }
    int CollectionSize(const std::string& c) const override {
        return c == "form_buttons" ? buttons : 0;
    }
    bool CollectionValue(const std::string& c, int i, const std::string& b, json::Value& out) const override {
        if (c != "form_buttons")
            return false;
        if (i < 0 || i >= buttons) {
            if (b == "#form_button_text" || b == "#form_button_texture" || b == "#form_button_texture_file_system") {
                out = json::Value(std::string());
                return true;
            }
            return false;
        }
        if (b == "#form_button_text")
            out = json::Value("§lButton " + std::to_string(i) + "\n§r§7" + std::to_string(10 + 3 * i) +
                              " playing");
        else if (b == "#form_button_texture")
            out = json::Value(i % 3 == 0 ? std::string() : "textures/ui/icon_" + std::to_string(i % 5));
        else if (b == "#form_button_texture_file_system")
            out = json::Value(std::string(i % 3 == 0 ? "" : "InUserPackage"));
        else if (b == "#form_button_contents")
            out = json::Value(static_cast<double>(buttons));
        else
            return false;
        return true;
    }
    std::vector<FactoryItem> Factory(const std::string& name) const override {
        std::vector<FactoryItem> result;
        if (name == "server_form_factory") {
            auto& item = result.emplace_back();
            item.id = "long_form";
            item.properties.emplace("#title_text", json::Value(title));
            item.properties.emplace("#form_text", json::Value(content));
        } else if (!name.empty()) {
            for (int i = 0; i < buttons; ++i)
                result.push_back({"button", {}, "form_buttons", i});
        }
        return result;
    }
};
} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> roots;
    bool animTree = false;
    FormData data;
    data.title = "Form";
    data.content = "Choose an option below.";
    int frames = 120;
    std::string rootRef = "server_form.third_party_server_screen";
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--anim-tree")
            animTree = true;
        else if (arg == "--title" && i + 1 < argc)
            data.title = argv[++i];
        else if (arg == "--buttons" && i + 1 < argc)
            data.buttons = std::atoi(argv[++i]);
        else if (arg == "--root" && i + 1 < argc)
            rootRef = argv[++i];
        else if (arg == "--frames" && i + 1 < argc)
            frames = std::atoi(argv[++i]);
        else
            roots.push_back(arg);
    }
    Vars rootVars{{"$desktop_screen", json::Value(true)},   {"$pocket_screen", json::Value(false)},
                  {"$console_screen", json::Value(false)},  {"$gamepad_screen", json::Value(false)},
                  {"$touch", json::Value(false)},           {"$education_edition", json::Value(false)},
                  {"$is_holographic", json::Value(false)}};
    if (std::getenv("FORMBENCH_NO_LOADING_BARS"))
        rootVars.emplace("$use_loading_bars", json::Value(false));
    UiLibrary library;
    auto t = Clock::now();
    library.SetRoots(roots);
    if (!library.Scan()) {
        std::puts("no ui");
        return 1;
    }
    const double scan = since(t);
    t = Clock::now();
    BuildReport report;
    auto tree = BuildTree(library, rootRef, rootVars, report, true);
    const double build = since(t);
    if (!tree) {
        std::puts("no tree");
        return 1;
    }
    AnimHost anim;
    UiServices services;
    services.anim = &anim;
    services.hostWidgetAnimationState = true;
    services.textWidth = [](const std::string& text, float scale, FontKind) {
        return static_cast<float>(text.size()) * 6.f * scale;
    };
    services.lineHeight = [](float scale, FontKind) { return 9.f * scale; };
    services.resolveFont = [](FontKind f) { return f; };
    double factoryMs = 0, animMs = 0;
    int factoryCalls = 0, animCalls = 0, animMisses = 0;
    services.factoryTemplate = [&](DeferredFactory& factory) {
        const auto s = Clock::now();
        BuildReport r;
        auto node = CompileFactory(library, factory, r);
        factoryMs += since(s);
        ++factoryCalls;
        return node;
    };
    std::unordered_map<std::string, json::Value> animCache;
    services.animDef = [&](const std::string& ref, const std::string& ns) -> json::Value {
        const auto s = Clock::now();
        ++animCalls;
        std::string full = ref;
        if (!full.empty() && full[0] == '@')
            full.erase(0, 1);
        if (!full.contains('.'))
            full = ns + "." + full;
        json::Value result;
        if (auto cached = animCache.find(full); cached != animCache.end())
            result = cached->second;
        else {
            ++animMisses;
            json::Value props = json::Value::MakeObject();
            if (animTree) {
                BuildReport r;
                if (auto node = BuildTree(library, full, rootVars, r))
                    props = node->props;
            } else {
                const auto dot = full.find('.');
                if (const auto* def = library.Find(full.substr(0, dot), full.substr(dot + 1)))
                    props = def->resolvedJson ? *def->resolvedJson : *def->json;
            }
            result = animCache.emplace(full, std::move(props)).first->second;
        }
        animMs += since(s);
        return result;
    };
    EvaluationCache cache;
    const float w = 427, h = 240;
    t = Clock::now();
    const LNode* root = EvaluateTree(*tree, data, services, cache, w, h);
    const double first = since(t);
    std::printf("scan %.1f ms, build %.1f ms (%zu nodes), first evaluate %.1f ms (factories %d: %.1f ms, "
                "anim defs %d calls %d compiled: %.1f ms), root %s\n",
                scan, build, report.nodes, first, factoryCalls, factoryMs, animCalls, animMisses, animMs,
                root ? "ok" : "null");
    std::vector<double> times;
    std::size_t rebuilt = 0;
    const auto count = [](const auto& self, const LNode& n) -> std::size_t {
        std::size_t total = 1;
        for (const auto& kid : n.kids)
            total += self(self, *kid);
        return total;
    };
    std::size_t nodes = 0;
    for (int i = 0; i < frames; ++i) {
        anim.now += 1.0 / 60;
        cache.collectVolatileReasons = i == frames - 1;
        t = Clock::now();
        const LNode* result = EvaluateTree(*tree, data, services, cache, w, h);
        times.push_back(since(t));
        // Rebuilt = controls in the tree that were not moved over from the previous one.
        nodes = result ? count(count, *result) : 0;
        if (i >= frames / 2)
            rebuilt += nodes - std::min(nodes, cache.reusedControls);
    }
    std::ranges::sort(times);
    std::printf("frames: median %.3f ms, p90 %.3f ms; tree %zu controls, settled rebuilt/frame %.1f\n",
                times[times.size() / 2], times[times.size() * 9 / 10], nodes,
                static_cast<double>(rebuilt) / (frames - frames / 2));
    return 0;
    if (!cache.volatileReasons.empty()) {
        std::printf("volatile:");
        for (const auto& [why, n] : cache.volatileReasons)
            std::printf(" [%s: %zu]", why.c_str(), n);
        std::printf("\n");
    }
}
