// Exercise every tab of the server shop and then return to the first one.
// Usage: jsonui-shopbench SERVER_PACK BASE_PACK [PNG_PREFIX]
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <jsonui/jsonui.hpp>
#include <set>
#include <unordered_map>
using namespace jsonui;
using Clock = std::chrono::steady_clock;

int main(int argc, char** argv) {
    if (argc < 3 || argc > 4)
        return 2;
    context ctx;
    if (!ctx.load_packs({argv[1], argv[2]}))
        return 1;
    ctx.definitions();
    std::unordered_map<std::string, int> radio;
    services host;
    host.radioSelection = &radio;
    const auto start = Clock::now();
    auto menu = ctx.create("chest.small_chest_screen",
                           {{"$container_title", value(std::string("cc_custom*eggwars_shop"))}});
    menu.set_services(host);
    menu.set_gui_scale(2);
    std::vector<bindings> slots(600);
    // The pack extracts tab names after 100 characters and product names
    // after 200. Its paired price buttons use the stack count as a flag.
    for (int i = 0; i < static_cast<int>(slots.size()); ++i) {
        auto& r = slots[i];
        std::string label;
        if (i < 45)
            label = std::to_string(i + 1);
        else if (i < 54)
            label = std::string(100, ' ') + "`Category " + std::to_string(i - 44);
        else if (i % 3 == 0)
            label = std::string(200, ' ') + "`Item " + std::to_string(i);
        else
            label = i % 3 == 1 ? "4 Iron" : "8 Gold";
        r["#hover_text"] = value(std::move(label));
        r["#item_id_aux"] = value(1);
        r["#item_renderer_data"] = value(1);
        r["#show_item"] = value(true);
        r["#inventory_stack_count"] = value(i >= 54 && i % 3 == 1 ? "2" : "");
    }
    menu.set_collection("container_items", std::move(slots));
    renderer raster(ctx.resources(), ctx.fonts());
    render_options options;
    options.gui_scale = 2;
    std::puts(
        "tab\tlayout_ms\tcontrols\tdraws\tcompiled\tfirst_slot\tlast_slot\tgreen\tred\titems\tpixel_hash");
    std::set<int> selected;
    unsigned long long initialHash = 0;
    bool valid = true;
    for (int step = 0; step < 10; ++step) {
        auto begin = step ? Clock::now() : start;
        int tab = step % 9;
        radio["navigation_tab"] = tab;
        menu.set("#probe", value(step));
        auto& frame = menu.layout({640, 360});
        double ms = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
        int first = 10000, last = -1;
        int green = 0, red = 0, items = 0;
        for (auto& c : frame.controls) {
            green += c.id == "eggwars_shop_buy_button_can_afford";
            red += c.id == "eggwars_shop_buy_button_cannot_afford";
            items += c.text.starts_with("Item ");
            if (c.collection == "container_items" && c.path.contains("_shop_content/") && c.index >= 54) {
                first = std::min(first, c.index);
                last = std::max(last, c.index);
            }
        }
        const int count = tab == 3 ? 21 : 18;
        valid &= first == (tab + 1) * 54 && last == (tab == 3 ? 548 : first + 53) && green == count &&
                 red == count && items == count;
        if (last >= 0)
            selected.insert(first);
        auto img = raster.render(frame, options);
        if (argc == 4 && !save_png(std::string(argv[3]) + std::to_string(step) + ".png", img))
            return 2;
        unsigned long long hash = 14695981039346656037ull;
        for (auto b : img.rgba)
            hash = (hash ^ b) * 1099511628211ull;
        if (step == 0)
            initialHash = hash;
        else if (tab == 0)
            valid &= initialHash == hash;
        std::printf("%d\t%.4f\t%zu\t%zu\t%zu\t%d\t%d\t%d\t%d\t%d\t%016llx\n", tab, ms, frame.controls.size(),
                    frame.draws.size(), menu.report().nodes, first, last, green, red, items, hash);
        std::fflush(stdout);
    }
    return valid && selected.size() == 9 ? 0 : 1;
}
