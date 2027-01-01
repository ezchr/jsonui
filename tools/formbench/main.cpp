// jsonui-formbench: a server form evaluated the way a game client hosts it at the engine level
// (UiLibrary + BuildTree + EvaluationCache), to measure the first-open cost and idle frames.
//
//   jsonui-formbench [--anim-tree] [--title T] [--buttons N] [--frames N] [--chest FILE] [--opens N] UI_DIR...
//
// --chest opens a container menu instead of a form: {"title": "...", "slots": 54, "items": {"6":
// {"id": "...", "name": "...", "lore": ["..."]}}}, the way servers draw their menus. --opens N
// opens the screen again N times with an empty cache and prints the median (also for a profiler).
// --builds N does the same for compiling the screen.
// --defer leaves out the branches that MarkHiddenBranches finds and compares what shows with the full
// screen. --radio GROUP=N measures selecting toggle N of a group.
// UI_DIRs are listed highest priority first (server pack ui/, then vanilla ui/). --anim-tree
// resolves animation references by compiling a tree per reference (as some hosts do) instead of
// reading the definition.
#include <jsonui/detail/JsonUi.hpp>
#include <jsonui/detail/UiLayout.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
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

struct ChestData final : UiData {
    struct Item {
        std::string id, hover;
    };
    std::string title;
    std::vector<Item> items;
    bool Load(const char* path) {
        std::ifstream in(path, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        json::Value root;
        std::string error;
        if (!json::Value::Parse(text, root, error) || !root.IsObject())
            return false;
        const auto word = [](const json::Value& object, const char* key) {
            const auto* value = object.Find(key);
            return value ? value->StringOr("") : std::string();
        };
        title = word(root, "title");
        const auto* slots = root.Find("slots");
        items.resize(slots ? static_cast<std::size_t>(slots->NumberOr(27)) : 27);
        if (const auto* list = root.Find("items"))
            for (const auto& [slot, value] : list->ObjectOrEmpty()) {
                const auto index = static_cast<std::size_t>(std::atoi(slot.c_str()));
                if (index >= items.size())
                    continue;
                items[index] = {word(value, "id"), word(value, "name")};
                if (const auto* lore = value.Find("lore"))
                    for (const auto& line : lore->ArrayOrEmpty())
                        items[index].hover += "\n" + line.StringOr("");
            }
        return true;
    }
    bool Global(const std::string&, json::Value&) const override {
        return false;
    }
    int CollectionSize(const std::string& c) const override {
        return c == "container_items"       ? static_cast<int>(items.size())
               : c == "inventory_items"     ? 27
               : c == "hotbar_items"        ? 9
               : c == "combined_hotbar_and_inventory_items" ? 36
                                            : 0;
    }
    bool CollectionValue(const std::string& c, int i, const std::string& b, json::Value& out) const override {
        if (i < 0 || i >= CollectionSize(c))
            return false;
        const Item none;
        const Item& item = c == "container_items" ? items[static_cast<std::size_t>(i)] : none;
        const bool empty = item.hover.empty();
        if (b == "#hover_text")
            out = json::Value(item.hover);
        else if (b == "#item_id_aux" || b == "#item_renderer_data")
            out = json::Value(empty ? 0.0 : 1.0);
        else if (b == "#show_item")
            out = json::Value(!empty);
        else if (b == "#inventory_stack_count")
            out = json::Value(std::string());
        else if (b == "#stack_count_visible" || b == "#item_durability_visible" || b == "#item_storage_visible" ||
                 b == "#inactive_item" || b == "#slot_selected" || b == "#is_selected_slot" ||
                 b == "#is_item_locked" || b == "#item_lock_cell_image_visible")
            out = json::Value(false);
        else if (b == "#item_durability_total_amount" || b == "#item_durability_current_amount" ||
                 b == "#item_storage_total_amount" || b == "#item_storage_current_amount" ||
                 b == "#container_item_background" || b == "#container_item_modifier")
            out = json::Value(0.0);
        else
            return false;
        return true;
    }
    std::vector<FactoryItem> Factory(const std::string&) const override {
        return {};
    }
};
} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> roots;
    bool animTree = false;
    FormData form;
    FormData& data = form;
    ChestData chest;
    bool isChest = false;
    int opens = 0, builds = 0;
    bool defer = false;
    std::string radioGroup;
    int radioIndex = 0;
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
        else if (arg == "--defer")
            defer = true;
        else if (arg == "--radio" && i + 1 < argc) {
            radioGroup = argv[++i];
            if (const auto split = radioGroup.find('='); split != std::string::npos) {
                radioIndex = std::atoi(radioGroup.c_str() + split + 1);
                radioGroup.resize(split);
            }
        } else if (arg == "--builds" && i + 1 < argc)
            builds = std::atoi(argv[++i]);
        else if (arg == "--opens" && i + 1 < argc)
            opens = std::atoi(argv[++i]);
        else if (arg == "--chest" && i + 1 < argc) {
            isChest = chest.Load(argv[++i]);
            rootRef = "chest.small_chest_screen";
        } else if (arg == "--frames" && i + 1 < argc)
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
    if (isChest) {
        rootVars["$container_title"] = json::Value(chest.title);
        rootVars["$localize_title"] = json::Value(false);
    }
    const UiData& host = isChest ? static_cast<const UiData&>(chest) : form;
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
    if (builds > 0) {
        std::vector<double> each;
        for (int i = 0; i < builds; ++i) {
            BuildReport again;
            t = Clock::now();
            const auto other = BuildTree(library, rootRef, rootVars, again, true);
            each.push_back(since(t));
        }
        std::ranges::sort(each);
        std::printf("build again: median %.2f ms, best %.2f ms\n", each[each.size() / 2], each[0]);
    }
    if (!tree) {
        std::puts("no tree");
        return 1;
    }
    AnimHost anim;
    UiServices services;
    services.anim = &anim;
    services.hostWidgetPresentation = true;
    services.hostWidgetAnimationState = !isChest;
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
        if (node && defer)
            MarkHiddenBranches(*node);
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
    std::unordered_map<std::string, int> radio;
    services.radioSelection = &radio;
    services.cacheHostReads = true;
    const float w = 427, h = 240;
    if (defer) {
        const auto differences = [&](const LNode& full, const LNode& lean) {
            std::size_t count = 0;
            const auto compare = [&](const auto& self, const LNode& a, const LNode& b) -> void {
                if (!a.visible && !b.visible)
                    return;
                if (a.visible != b.visible || a.id != b.id || a.ax != b.ax || a.ay != b.ay || a.w != b.w ||
                    a.h != b.h || a.text != b.text || a.layer != b.layer || a.alpha != b.alpha) {
                    if (count++ < 5)
                        std::printf("  differs: %s (%.1f %.1f %.1f %.1f '%s') (%.1f %.1f %.1f %.1f '%s')\n",
                                    a.instanceKey.c_str(), a.ax, a.ay, a.w, a.h, a.text.c_str(), b.ax, b.ay,
                                    b.w, b.h, b.text.c_str());
                    return;
                }
                if (a.kids.size() != b.kids.size()) {
                    std::printf("  differs: %s has %zu children, then %zu\n", a.instanceKey.c_str(),
                                a.kids.size(), b.kids.size());
                    ++count;
                    return;
                }
                for (std::size_t i = 0; i < a.kids.size(); ++i)
                    self(self, *a.kids[i], *b.kids[i]);
            };
            compare(compare, full, lean);
            return count;
        };
        const auto fill = [](UiServices from, AnimHost& host) {
            from.anim = &host;
            return from;
        };
        BuildReport again;
        const auto plain = BuildTree(library, rootRef, rootVars, again, true);
        AnimHost fullHost, leanHost;
        auto fullServices = fill(services, fullHost);
        const auto leanServices = fill(services, leanHost);
        fullServices.factoryTemplate = [&](DeferredFactory& factory) {
            BuildReport r;
            return CompileFactory(library, factory, r);
        };
        EvaluationCache fullCache, leanCache;
        const auto check = [&](const char* step) {
            const auto* full = EvaluateTree(*plain, host, fullServices, fullCache, w, h);
            const auto* lean = EvaluateTree(*tree, host, leanServices, leanCache, w, h);
            std::printf("%s: %zu differences\n", step, full && lean ? differences(*full, *lean) : 1);
        };
        t = Clock::now();
        std::vector<std::string> unclear;
        const auto marked = MarkHiddenBranches(*tree, &unclear);
        std::printf("marked %zu branches in %.2f ms, %zu unclear searches\n", marked, since(t), unclear.size());
        for (std::size_t i = 0; i < std::min<std::size_t>(unclear.size(), 12); ++i)
            std::printf("  %s\n", unclear[i].c_str());
        check("opened");
        for (int step = 1; step <= 90; ++step) {
            fullHost.now = leanHost.now = step / 30.0;
            if (step == 90)
                check("after three seconds");
        }
        if (!radioGroup.empty()) {
            radio[radioGroup] = radioIndex;
            check("another tab");
            radio[radioGroup] = 0;
            check("the first tab again");
            radio.clear();
        }
    }
    EvaluationCache cache;
    t = Clock::now();
    const LNode* root = EvaluateTree(*tree, host, services, cache, w, h);
    const double first = since(t);
    std::printf("scan %.1f ms, build %.1f ms (%zu nodes), first evaluate %.1f ms (factories %d: %.1f ms, "
                "anim defs %d calls %d compiled: %.1f ms), root %s\n",
                scan, build, report.nodes, first, factoryCalls, factoryMs, animCalls, animMisses, animMs,
                root ? "ok" : "null");
    std::vector<double> times;
    for (int i = 0; i < opens; ++i) {
        EvaluationCache fresh;
        AnimHost restarted;
        services.anim = &restarted;
        t = Clock::now();
        EvaluateTree(*tree, host, services, fresh, w, h);
        times.push_back(since(t));
    }
    if (opens > 0) {
        std::ranges::sort(times);
        std::printf("open again: median %.2f ms, best %.2f ms\n", times[times.size() / 2], times[0]);
        times.clear();
        services.anim = &anim;
    }
    if (!radioGroup.empty()) {
        EvaluationCache fresh;
        EvaluateTree(*tree, host, services, fresh, w, h);
        radio[radioGroup] = radioIndex;
        t = Clock::now();
        EvaluateTree(*tree, host, services, fresh, w, h);
        const double shown = since(t);
        radio[radioGroup] = 0;
        t = Clock::now();
        EvaluateTree(*tree, host, services, fresh, w, h);
        std::printf("select toggle %d: %.2f ms, back: %.2f ms\n", radioIndex, shown, since(t));
        radio.clear();
    }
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
        const LNode* result = EvaluateTree(*tree, host, services, cache, w, h);
        times.push_back(since(t));
        // Rebuilt = controls in the tree that were not moved over from the previous one.
        nodes = result ? count(count, *result) : 0;
        if (i >= frames / 2)
            rebuilt += nodes - std::min(nodes, cache.reusedControls);
    }
    std::ranges::sort(times);
    std::size_t hidden = 0;
    const auto countHidden = [&](const auto& self, const LNode& n, bool visible) -> void {
        visible = visible && n.visible;
        hidden += !visible;
        for (const auto& kid : n.kids)
            self(self, *kid, visible);
    };
    if (cache.Tree())
        countHidden(countHidden, *cache.Tree(), true);
    std::printf("%zu of the controls are hidden\n", hidden);
    std::printf("frames: median %.3f ms, p90 %.3f ms; tree %zu controls, settled rebuilt/frame %.1f\n",
                times[times.size() / 2], times[times.size() * 9 / 10], nodes,
                static_cast<double>(rebuilt) / (frames - frames / 2));
    if (!cache.volatileReasons.empty()) {
        std::printf("volatile:");
        for (const auto& [why, n] : cache.volatileReasons)
            std::printf(" [%s: %zu]", why.c_str(), n);
        std::printf("\n");
    }
    return 0;
}
