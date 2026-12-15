#include <jsonui/jsonui.hpp>
#include <jsonui/sprite.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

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

const control* find(const frame& scene, std::string_view id, int index = -2) {
    const auto it = std::ranges::find_if(scene.controls, [&](const auto& node) {
        return node.id == id && (index == -2 || index == node.index);
    });
    return it == scene.controls.end() ? nullptr : &*it;
}

const control& get(const frame& scene, std::string_view id, int index = -2) {
    const auto* node = find(scene, id, index);
    if (!node)
        throw std::runtime_error("missing test control: " + std::string(id));
    return *node;
}

bool close(double a, double b) {
    return std::abs(a - b) < 0.001;
}

double numeric(const control& node, std::string_view key) {
    const auto* result = node.property_bag.Find(key);
    return result ? result->NumberOr(-9999) : -9999;
}

}

int main() {
    context ctx;
    std::string galleryError;
    value wheelDocument;
    CHECK(value::Parse(R"JSON({
        "namespace":"palette",
        "malformed":{"type":"selection_wheel","state_controls":{"control_name":"plain"}},
        "diagnostics_page":{"type":"screen","$skip_jade|default":false,"controls":[
            {"jade":{"type":"panel"}},
            {"selector":{"type":"selection_wheel","state_controls":[
                {},{"control_name":null},{"control_name":""},{"control_name":false},
                {"control_name":"suspended","ignored":true},{"control_name":"jade"}
            ],"controls":[{"jade":{"type":"image","texture":"textures/jade","ignored":"$skip_jade"}}]}}
        ]},
        "page":{"type":"screen","gamepad_cursor_deflection_mode":"$deflection","$deflection|default":true,"controls":[
            {"wheel":{"type":"selection_wheel","size":[120,80],"anchor_from":"top_left",
                "anchor_to":"top_left","inner_radius":0.25,"outer_radius":1,"slice_count":4,
                "initial_button_slice":2,"focus_enabled":true,"hover_button_name":"button.swatch_hover",
                "select_button_name":"button.swatch_pick","analog_button_name":"button.swatch_analog",
                "iterate_left_button_name":"button.swatch_prev","iterate_right_button_name":"button.swatch_next",
                "button_mappings":[
                    {"from_button_id":"button.quick_swatches","to_button_id":"('button.select_' + 'blue')",
                        "mapping_type":"global"},
                    {"from_button_id":"button.gamepad_swatch","to_button_id":"button.select_yellow",
                        "mapping_type":"pressed","input_mode_condition":"gamepad"},
                    {"from_button_id":"button.mouse_swatch","to_button_id":"button.select_red",
                        "mapping_type":"global","input_mode_condition":"not_gamepad"}
                ],
                "$skip_primer":true,"$state_name":"blue",
                "state_controls":"$swatches",
                "$swatches":[{"control_name":"primer","ignored":"$skip_primer","$skip_primer":false},
                    {"control_name":"undercoat","ignored":1},false,
                    {"control_name":"plain"},{"control_name":"missing"},
                    {"control_name":"$state_name","$state_name":"red","ignored":0},
                    {"control_name":"$state_name","$shade":"yellow","$state_name":"red",
                        "variables":{"requires":"($shade = 'yellow')","$state_name":"$shade"}},
                    {"control_name":"$state_name","$use_green":false,"variables":[
                        {"requires":true,"$use_green":true},
                        {"requires":"$use_green","$state_name":"green"}
                    ]},
                    {"control_name":"$state_name"}],
                "controls":[
                    {"primer":{"type":"image","texture":"textures/primer","visible":false}},
                    {"undercoat":{"type":"image","texture":"textures/undercoat","visible":false}},
                    {"deeper":{"type":"panel","controls":[
                        {"red":{"type":"image","texture":"textures/distant_red","visible":false}}
                    ]}},
                    {"plain":{"type":"image","texture":"textures/plain"}},
                    {"red":{"type":"image","texture":"textures/red","visible":false}},
                    {"nested":{"type":"panel","controls":[
                        {"yellow":{"type":"image","texture":"textures/yellow"}},
                        {"green":{"type":"image","texture":"textures/green"}},
                        {"blue":{"type":"image","texture":"textures/blue"}}
                    ]}}
                ]}},
            {"inactive":{"type":"selection_wheel","size":[15,15],"offset":[125,0],
                "anchor_from":"top_left","anchor_to":"top_left","slice_count":0,"initial_button_slice":1,
                "iterate_right_button_name":"button.swatch_next","state_controls":[],"enabled":false}},
            {"six":{"type":"selection_wheel","size":[30,60],"offset":[125,25],"initial_button_slice":6,
                "anchor_from":"top_left","anchor_to":"top_left","slice_count":6,"state_controls":[]}}
        ]}
    })JSON",
                       wheelDocument, galleryError));
    auto palette = ctx.create_document(wheelDocument, "palette.page");
    input_router wheelRouter;
    const auto& baseWheel = palette.layout({160, 100});
    CHECK(get(baseWheel, "wheel").wheel_slice == 2 && numeric(get(baseWheel, "wheel"), "#hover_slice") == -1);
    CHECK(find(baseWheel, "green") && !find(baseWheel, "plain") && !find(baseWheel, "yellow"));
    CHECK(get(baseWheel, "wheel").wheel_states ==
          std::vector<std::string>({"plain", "red", "yellow", "green", "blue"}));
    CHECK(get(baseWheel, "inactive").wheel_slice == -1);
    CHECK(palette.report().unresolvedVariables.empty());
    auto malformed = ctx.create_document(wheelDocument, "palette.malformed");
    CHECK(get(malformed.layout({160, 100}), "malformed").wheel_states.empty());
    CHECK(malformed.report().invalidControls.contains("palette.malformed: state_controls must be an array"));
    auto diagnostics = ctx.create_document(wheelDocument, "palette.diagnostics_page");
    const std::string missingJade =
        "palette.diagnostics_page/selector: UI control name could not be resolved: "
        "'jade' (referenced by control 'selector')";
    const std::string invalidName =
        "palette.diagnostics_page/selector: state_controls.control_name must be a string";
    diagnostics.set_variable("$skip_jade", value(true));
    CHECK(get(diagnostics.layout({160, 100}), "selector").wheel_states.empty());
    CHECK(diagnostics.report().invalidControls.size() == 2);
    CHECK(diagnostics.report().invalidControls.contains(missingJade));
    CHECK(diagnostics.report().invalidControls.contains(invalidName));
    diagnostics.set_variable("$skip_jade", value(false));
    CHECK(get(diagnostics.layout({160, 100}), "selector").wheel_states == std::vector<std::string>{"jade"});
    CHECK(diagnostics.compilation_count() == 2);
    CHECK(diagnostics.report().invalidControls.size() == 1);
    CHECK(diagnostics.report().invalidControls.contains(invalidName));
    diagnostics.set_variable("$skip_jade", value(true));
    diagnostics.layout({160, 100});
    CHECK(diagnostics.report().invalidControls.contains(missingJade));
    const auto moveWheel = [&](float x, float y, int slice) {
        auto events = wheelRouter.move(palette.layout({160, 100}), 0, x, y);
        const auto change = std::ranges::find_if(events, [](const auto& event) {
            return event.phase == input_phase::change && event.property == "#hover_slice";
        });
        if (change == events.end() || change->data.IntegerOr(-2) != slice ||
            change->action != "button.swatch_hover")
            return false;
        palette.apply_input(events);
        const auto& scene = palette.layout({160, 100});
        return get(scene, "wheel").wheel_slice == slice &&
               numeric(get(scene, "wheel"), "#hover_slice") == slice;
    };
    CHECK(moveWheel(60, 15, 0) && find(palette.layout({160, 100}), "red"));
    CHECK(get(palette.layout({160, 100}), "red").properties.Find("texture")->StringOr("") == "textures/red");
    CHECK(moveWheel(100, 40, 1));
    CHECK(moveWheel(60, 70, 2));
    CHECK(moveWheel(30, 40, 3));
    CHECK(moveWheel(70, 40, -1) && find(palette.layout({160, 100}), "plain"));
    CHECK(moveWheel(60, 15, 0));
    CHECK(moveWheel(101, 40, -1));
    palette.fire("button.gamepad_swatch");
    CHECK(get(palette.layout({160, 100}), "wheel").wheel_slice == -1);
    palette.apply_input(wheelRouter.press(palette.layout({160, 100}), 0, 60, 15));
    palette.fire("button.gamepad_swatch");
    CHECK(get(palette.layout({160, 100}), "wheel").wheel_slice == -1);
    CHECK(palette.set_input_mode(input_mode::gamepad_and_mouse));
    palette.fire("button.gamepad_swatch");
    palette.fire("button.mouse_swatch");
    CHECK(find(palette.layout({160, 100}), "yellow"));
    auto pick = wheelRouter.release(palette.layout({160, 100}), 0, 60, 15);
    CHECK(std::ranges::any_of(pick, [](const auto& event) {
        return event.phase == input_phase::activate && event.action == "button.swatch_pick" &&
               event.data.IntegerOr(-2) == 0;
    }));
    palette.apply_input(pick);
    palette.apply_input(wheelRouter.navigate(palette.layout({160, 100}), focus_direction::left));
    CHECK(get(palette.layout({160, 100}), "wheel").wheel_slice == 3);
    palette.fire("button.swatch_next");
    CHECK(get(palette.layout({160, 100}), "wheel").wheel_slice == 0);
    palette.fire("button.quick_swatches");
    CHECK(find(palette.layout({160, 100}), "blue"));
    palette.fire("button.select_green");
    CHECK(get(palette.layout({160, 100}), "wheel").wheel_slice == 2);
    CHECK(palette.set_input_mode(input_mode::gamepad));
    palette.fire("button.gamepad_swatch");
    CHECK(find(palette.layout({160, 100}), "green"));
    palette.fire("button.swatch_next");
    CHECK(find(palette.layout({160, 100}), "green"));
    CHECK(palette.set_input_mode(input_mode::touch));
    palette.fire("button.select_yellow");
    CHECK(find(palette.layout({160, 100}), "green"));
    CHECK(palette.set_input_mode(input_mode::none));
    palette.fire("button.select_yellow");
    CHECK(find(palette.layout({160, 100}), "green"));
    CHECK(palette.set_input_mode(input_mode::motion_controller));
    palette.fire("button.select_yellow");
    CHECK(find(palette.layout({160, 100}), "green"));
    palette.apply_input(wheelRouter.move(palette.layout({160, 100}), 0, 60, 40));
    CHECK(get(palette.layout({160, 100}), "wheel").wheel_slice == -1);
    CHECK(palette.set_input_mode(input_mode::gamepad));
    palette.fire("button.gamepad_swatch");
    CHECK(find(palette.layout({160, 100}), "yellow"));
    CHECK(palette.set_input_mode(input_mode::keyboard_mouse));
    palette.fire("button.mouse_swatch");
    CHECK(find(palette.layout({160, 100}), "red"));
    palette.fire("button.select_green");
    CHECK(palette.set_input_mode(input_mode::gamepad));
    auto analog = wheelRouter.analog(palette.layout({160, 100}), 145, 40);
    CHECK(analog.size() == 1 && analog[0].action == "button.swatch_analog" && analog[0].data.IntegerOr(-2) == 1);
    palette.apply_input(analog);
    CHECK(find(palette.layout({160, 100}), "yellow"));
    palette.apply_input(wheelRouter.analog(palette.layout({160, 100}), 81, 50));
    CHECK(find(palette.layout({160, 100}), "plain"));
    CHECK(wheelRouter.activate(palette.layout({160, 100})).empty());
    CHECK(palette.set_input_mode(input_mode::motion_controller));
    CHECK(wheelRouter.analog(palette.layout({160, 100}), 145, 40).empty());
    const auto motion = wheelRouter.analog(palette.layout({160, 100}), 60, 15);
    CHECK(motion.size() == 1 && motion[0].action == "button.swatch_hover" && motion[0].data.IntegerOr(-2) == 0);
    palette.apply_input(motion);
    CHECK(palette.set_input_mode(input_mode::gamepad));
    palette.set_variable("$deflection", value(false));
    const auto undeflected = wheelRouter.analog(palette.layout({160, 100}), 145, 40);
    CHECK(undeflected.size() == 1 && undeflected[0].action == "button.swatch_hover" &&
          undeflected[0].data.IntegerOr(-2) == -1);
    palette.apply_input(undeflected);
    CHECK(palette.set_input_mode(input_mode::keyboard_mouse));
    palette.apply_input(wheelRouter.navigate(palette.layout({160, 100}), focus_direction::left));
    CHECK(find(palette.layout({160, 100}), "red"));
    palette.apply_input(wheelRouter.leave());
    CHECK(find(palette.layout({160, 100}), "plain"));
    CHECK(get(palette.layout({160, 100}), "six").wheel_slice == -1);
    palette.apply_input(wheelRouter.move(palette.layout({160, 100}), 0, 134, 45));
    CHECK(get(palette.layout({160, 100}), "six").wheel_slice == 0);
    palette.apply_input(wheelRouter.move(palette.layout({160, 100}), 0, 150, 54));
    CHECK(get(palette.layout({160, 100}), "six").wheel_slice == 2);

    CHECK(value::Parse(R"({
        "namespace":"dial_stack",
        "wheel":{"type":"selection_wheel","slice_count":4,"size":[80,80],"state_controls":[],
            "hover_button_name":"button.dial_hover"},
        "page":{"type":"screen","controls":[
            {"underlay":{"type":"button","size":[80,80]}},
            {"middle@dial_stack.wheel":{"layer":1,"consume_event":"$middle_consumes"}},
            {"top@dial_stack.wheel":{"layer":2,"consume_event":0}}
        ]}
    })",
                       wheelDocument, galleryError));
    auto stack = ctx.create_document(wheelDocument, "dial_stack.page");
    input_router stackRouter;
    const extent dialSize{80, 80};
    const auto sample = [&] {
        return stackRouter.move(stack.layout(dialSize), 0, 40, 10);
    };
    const auto hasPhase = [](const std::vector<input_event>& events, input_phase phase,
                             std::string_view path) {
        return std::ranges::any_of(events, [&](const input_event& event) {
            return event.phase == phase && event.path == path;
        });
    };
    const auto stopped = sample();
    CHECK(hasPhase(stopped, input_phase::change, "page/top"));
    CHECK(hasPhase(stopped, input_phase::change, "page/middle"));
    CHECK(!hasPhase(stopped, input_phase::hover_enter, "page/underlay"));
    stack.apply_input(stopped);
    CHECK(sample().empty());
    stack.set_variable("$middle_consumes", value(false));
    const auto passed = sample();
    CHECK(passed.size() == 1 && hasPhase(passed, input_phase::hover_enter, "page/underlay"));
    stack.apply_input(passed);
    CHECK(get(stack.layout(dialSize), "underlay").property_bag.Find("#hovered")->BoolOr(false));
    stack.set_variable("$middle_consumes", value(true));
    const auto blockedAgain = sample();
    CHECK(blockedAgain.size() == 1 && hasPhase(blockedAgain, input_phase::hover_leave, "page/underlay"));

    CHECK(value::Parse(R"({
        "namespace":"map_popup",
        "page":{"type":"screen","controls":[
            {"popup":{"type":"input_panel","modal":"$is_modal","$is_modal|default":true,
                "inline_modal":true,"gamepad_deflection_mode":1,"size":[100,100],
                "anchor_from":"top_left","anchor_to":"top_left","controls":[
                    {"dial":{"type":"selection_wheel","slice_count":4,"size":[50,50],"state_controls":[],
                        "anchor_from":"top_left","anchor_to":"top_left","focus_enabled":true,
                        "hover_button_name":"button.map_hover","analog_button_name":"button.map_analog"}}
                ]}}
        ]}
    })",
                       wheelDocument, galleryError));
    auto popup = ctx.create_document(wheelDocument, "map_popup.page");
    popup.set_input_mode(input_mode::gamepad);
    input_router popupRouter;
    const extent popupView{240, 160};
    popup.apply_input(popupRouter.press(popup.layout(popupView), 0, 25, 25));
    CHECK(popupRouter.focused() == "page/popup/dial");
    CHECK(popupRouter.analog(popup.layout(popupView), 121, 80).empty());
    const auto centered = popupRouter.analog(popup.layout(popupView), 122, 80);
    CHECK(centered.size() == 1 && centered[0].action == "button.map_analog" &&
          centered[0].data.IntegerOr(-2) == 1);
    popup.apply_input(centered);
    const auto neutral = popupRouter.analog(popup.layout(popupView), 120, 80);
    CHECK(neutral.size() == 1 && neutral[0].action == "button.map_hover" && neutral[0].data.IntegerOr(-2) == -1);
    popup.apply_input(neutral);
    popup.set_variable("$is_modal", value(false));
    CHECK(popupRouter.analog(popup.layout(popupView), 122, 80).empty());
    const auto local = popupRouter.analog(popup.layout(popupView), 25, 10);
    CHECK(local.size() == 1 && local[0].action == "button.map_hover" && local[0].data.IntegerOr(-2) == 0);

    std::cout << "Selection wheel checks passed\n";
}
