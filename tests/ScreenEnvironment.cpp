#include <jsonui/jsonui.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <unordered_set>

using namespace jsonui;
namespace fs = std::filesystem;

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            std::cerr << "line " << __LINE__ << ": " #condition "\n";                                        \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

namespace {
const control& find(const frame& scene, std::string_view name, int index = -2) {
    const auto it = std::ranges::find_if(scene.controls, [&](const auto& node) {
        return node.id == name && (index == -2 || node.index == index);
    });
    if (it == scene.controls.end())
        throw std::runtime_error("missing control: " + std::string(name));
    return *it;
}

double number(const control& node, std::string_view key) {
    const auto* property = node.property_bag.Find(key);
    return property ? property->NumberOr(-9999) : -9999;
}

std::vector<std::string> paths(const frame& scene, std::string_view name) {
    std::vector<std::string> result;
    for (const auto& node : scene.controls)
        if (node.id == name)
            result.push_back(node.path);
    return result;
}
}

int main() {
    context ctx;
    const extent view{320, 180};
    std::string gridError;
    const auto item = [](std::string id, std::string identity) {
        factory_item result;
        result.id = std::move(id);
        result.identity = std::move(identity);
        return result;
    };
    value profileDocument;
    CHECK(value::Parse(R"({
        "namespace":"seed_catalog",
        "sheet":{"type":"label","text":"Seed list","size":[30,12]},
        "card":{"type":"label","text":"Seed card","size":[20,18]},
        "catalog":{"type":"grid","grid_dimensions":[1,1],"grid_item_template":"$entry_template",
            "$desktop_screen|default":false,
            "variables":[
                {"requires":"$desktop_screen","$entry_template":"seed_catalog.sheet"},
                {"requires":"$pocket_screen","$entry_template":"seed_catalog.card"}]},
        "page":{"type":"screen","controls":[
            {"catalog@catalog":{}},
            {"samples":{"type":"factory","control_ids":{"insert":"sample@seed_catalog.catalog"}}}
        ]}
    })",
                       profileDocument, gridError));
    auto seedCatalog = ctx.create_document(profileDocument, "seed_catalog.page");
    seedCatalog.set_factory("samples", {item("insert", "seed-sample")});
    const auto& classic = seedCatalog.layout(view);
    CHECK(paths(classic, "sheet").size() == 2 && paths(classic, "card").empty());
    CHECK(find(classic, "sheet").text == "Seed list" && seedCatalog.report().invalidControls.empty());
    const auto classicCompilations = seedCatalog.compilation_count();
    seedCatalog.set_ui_profile(ui_profile::pocket);
    const auto& pocket = seedCatalog.layout(view);
    CHECK(paths(pocket, "card").size() == 2 && paths(pocket, "sheet").empty());
    CHECK(find(pocket, "card").text == "Seed card" && seedCatalog.report().invalidControls.empty());
    CHECK(seedCatalog.compilation_count() == classicCompilations + 1);
    seedCatalog.set_ui_profile(ui_profile::pocket);
    seedCatalog.layout(view);
    CHECK(seedCatalog.compilation_count() == classicCompilations + 1);
    seedCatalog.set_ui_profile(ui_profile::classic);
    CHECK(paths(seedCatalog.layout(view), "sheet").size() == 2);

    value smallTextDocument;
    CHECK(value::Parse(R"({
        "namespace":"small_text",
        "full":{"type":"screen","controls":[{"text":{"type":"label","text":"tfl","size":[60,12]}}]},
        "half":{"type":"screen","controls":[{"text":{"type":"label","text":"tfl","size":[60,12],"font_scale_factor":0.5}}]}
    })",
                       smallTextDocument, gridError));
    renderer textRenderer(ctx.resources(), ctx.fonts());
    // Half-size strokes share pixels, so filtering them gives blends that full-size text does not have.
    const auto colours = [&](std::string_view page) {
        auto label = ctx.create_document(smallTextDocument, page);
        render_options options;
        options.gui_scale = 2; // the built-in sheet's 16-texel cells at full size, pixel for pixel
        options.clear = 0xff000000;
        const auto drawn = textRenderer.render(label.layout(view), options);
        std::unordered_set<std::uint32_t> seen;
        for (std::size_t i = 0; i < drawn.rgba.size(); i += 4)
            seen.insert(drawn.rgba[i] | drawn.rgba[i + 1] << 8 | drawn.rgba[i + 2] << 16);
        return seen;
    };
    const auto fullSize = colours("small_text.full");
    CHECK(fullSize.size() == 2);
    CHECK(std::ranges::any_of(colours("small_text.half"), [&](auto c) { return !fullSize.contains(c); }));
    value screensDocument;
    CHECK(value::Parse(R"({
        "namespace":"form_screens",
        "entry":{"type":"panel","size":[10,10],"controls":[
            {"title":{"type":"label","text":"Entry","size":[10,10]}}]},
        "page":{"type":"screen","controls":[
            {"shop":{"type":"panel","visible":"#shop_open","bindings":[{"binding_name":"#shop_open"}],
                "controls":[{"a@form_screens.entry":{}},{"b@form_screens.entry":{}}]}},
            {"bank":{"type":"panel","visible":"#bank_open","bindings":[{"binding_name":"#bank_open"}],
                "controls":[{"c@form_screens.entry":{}},{"d@form_screens.entry":{}}]}}
        ]}
    })",
                       screensDocument, gridError));
    const auto rebuilt = [&](bool defer) {
        auto screens = ctx.create_document(screensDocument, "form_screens.page");
        services options;
        options.deferHiddenSubtrees = defer;
        screens.set_services(options);
        screens.set("#shop_open", value(true));
        screens.set("#bank_open", value(false));
        screens.layout(view);
        return screens.last_evaluation().rebuilt;
    };
    CHECK(rebuilt(true) + 4 == rebuilt(false)); // the hidden screen's two entries and their labels
    auto formScreens = ctx.create_document(screensDocument, "form_screens.page");
    services deferring;
    deferring.deferHiddenSubtrees = true;
    formScreens.set_services(deferring);
    formScreens.set("#shop_open", value(true));
    formScreens.set("#bank_open", value(false));
    CHECK(paths(formScreens.layout(view), "a").size() == 1 && paths(formScreens.layout(view), "c").empty());
    formScreens.set("#shop_open", value(false));
    formScreens.set("#bank_open", value(true));
    CHECK(paths(formScreens.layout(view), "c").size() == 1 && paths(formScreens.layout(view), "a").empty());

    value editionDocument;
    CHECK(value::Parse(R"JSON({
        "namespace":"studio_noticeboard",
        "page":{"type":"screen","controls":[
            {"capabilities":{"type":"panel","property_bag":{
                "#available":["$win10_edition","$is_xboxlive_enabled","$supports_add_friend",
                    "$is_publish","$test_infrastructure_disabled","$new_video_settings",
                    "$is_improve_input_response_platform_supported","$is_dynamic_textures_platform_supported"],
                "#unavailable":["$education_edition","$console_edition","$osx_edition","$pocket_edition",
                    "$build_platform_UWP","$apple_os","$google_os","$nx_os","$is_android","$is_chromebook",
                    "$is_ios","$is_ps4","$is_ps5","$is_win10_arm","$is_windows_10_mobile","$thirdpartyconsole",
                    "$xbox_one","$hide_xbox_live_icon","$device_must_be_removed_for_xbl_signin",
                    "$supports_hand_controllers","$fire_tv","$gear_vr","$is_holographic","$is_living_room_mode",
                    "$is_mobile_vr","$is_reality_mode","$is_settopbox","$oculus_rift","$psvr","$pre_release",
                    "$beta_build","$creator_build","$built_with_ore_ui_docs_and_tests"]
            }}},
            {"group_booking":{"type":"panel","ignored":"(not $education_edition)","controls":[
                {"booking_title":{"type":"label","text":"Book a group visit"}}
            ]
}
},
            {"studio_hours":{"type":"label","text":"Studio hours",
                "ignored":"(not ($is_publish and (not $pre_release)))"}}
        ]
}
    })JSON",
                       editionDocument, gridError));
    auto noticeboard = ctx.create_document(editionDocument, "studio_noticeboard.page");
    const auto checkFlags = [&](const frame& scene) {
        const auto& flags = find(scene, "capabilities").property_bag;
        const auto* available = flags.Find("#available");
        const auto* unavailable = flags.Find("#unavailable");
        return available && available->IsArray() && available->ArrayOrEmpty().size() == 8 &&
               std::ranges::all_of(available->ArrayOrEmpty(),
                                   [](const auto& flag) {
                                       return flag.IsBool() && flag.BoolOr();
                                   }) &&
               unavailable && unavailable->IsArray() && unavailable->ArrayOrEmpty().size() == 33 &&
               std::ranges::all_of(unavailable->ArrayOrEmpty(), [](const auto& flag) {
                   return flag.IsBool() && !flag.BoolOr();
               });
    };
    CHECK(checkFlags(noticeboard.layout(view)));
    CHECK(paths(noticeboard.layout(view), "booking_title").empty());
    CHECK(find(noticeboard.layout(view), "studio_hours").text == "Studio hours");
    CHECK(noticeboard.report().unresolvedVariables.empty());
    noticeboard.set_ui_profile(ui_profile::pocket);
    CHECK(checkFlags(noticeboard.layout(view)));
    noticeboard.set_variable("$education_edition", value(true));
    CHECK(find(noticeboard.layout(view), "booking_title").text == "Book a group visit");
    CHECK(noticeboard.unset_variable("$education_edition"));
    CHECK(paths(noticeboard.layout(view), "booking_title").empty());

    value inputModeDocument;
    CHECK(value::Parse(R"JSON({
        "namespace":"trail_map",
        "prompt":{"type":"label","text":"$instructions","$instructions|default":"Choose an input device",
            "property_bag":{"#modes":["$mouse","$touch","$game_pad","$gamepad_and_mouse"]},
            "variables":[
                {"requires":"$mouse","$instructions":"Click a marker"},
                {"requires":"$touch","$instructions":"Tap a marker"},
                {"requires":"$game_pad","$instructions":"Select a marker"},
                {"requires":"$gamepad_and_mouse","$instructions":"Point at a marker"}]},
        "page":{"type":"screen","controls":[
            {"instructions@prompt":{}},
            {"legend":{"type":"factory","control_ids":{"show":"legend_tip@trail_map.prompt"}}},
            {"tap_target":{"type":"button","ignored":"(not $touch)"}}
        ]}
    })JSON",
                       inputModeDocument, gridError));
    auto trailMap = ctx.create_document(inputModeDocument, "trail_map.page");
    trailMap.set_factory("legend", {item("show", "trail-legend")});
    const auto& initialMap = trailMap.layout(view);
    CHECK(find(initialMap, "instructions").text == "Click a marker");
    const auto legendPath = find(initialMap, "legend_tip").path;
    const std::pair<input_mode, std::string_view> samples[] = {
        {input_mode::touch, "Tap a marker"},
        {input_mode::gamepad, "Select a marker"},
        {input_mode::gamepad_and_mouse, "Point at a marker"},
        {input_mode::motion_controller, "Choose an input device"},
        {input_mode::none, "Choose an input device"},
        {input_mode::keyboard_mouse, "Click a marker"},
    };
    for (const auto& [mode, instructions] : samples) {
        const auto compilation = trailMap.compilation_count();
        CHECK(trailMap.set_input_mode(mode));
        CHECK(!trailMap.set_input_mode(mode));
        const auto& map = trailMap.layout(view);
        CHECK(find(map, "instructions").text == instructions);
        CHECK(find(map, "legend_tip").path == legendPath && find(map, "legend_tip").text == instructions);
        CHECK(paths(map, "tap_target").empty() == (mode != input_mode::touch));
        const auto* flags = find(map, "instructions").property_bag.Find("#modes");
        CHECK(flags && flags->IsArray() && flags->ArrayOrEmpty().size() == 4);
        CHECK(std::ranges::all_of(flags->ArrayOrEmpty(), [](const auto& flag) {
            return flag.IsBool();
        }));
        CHECK(std::ranges::count_if(flags->ArrayOrEmpty(), [](const auto& flag) {
                  return flag.BoolOr();
              }) == (mode == input_mode::none || mode == input_mode::motion_controller ? 0 : 1));
        CHECK(trailMap.compilation_count() == compilation + 1);
        CHECK(trailMap.report().unresolvedVariables.empty());
    }

    std::cout << "Screen profiles, editions, and input variables passed\n";
}
