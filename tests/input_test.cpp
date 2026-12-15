#include <algorithm>
#include <iostream>
#include <jsonui/jsonui.hpp>
#include <limits>
using namespace jsonui;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << __LINE__ << ": " #x "\n";                                                           \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

control make(std::string path, float x, float y, std::string type = "button") {
    control c;
    c.id = path;
    c.path = path;
    c.type = type;
    c.bounds = {x, y, 20, 20};
    c.clip = {0, 0, 100, 100};
    c.enabled = true;
    c.properties.Set("focus_enabled", value(true));
    return c;
}

int main() {
    frame scene;
    scene.viewport = {100, 100};
    scene.controls = {make("root/a", 0, 0), make("root/b", 30, 0), make("root/c", 30, 30, "edit_box")};
    input_router router;
    CHECK(router.press(scene, 1, 5, 5).size() == 2);
    CHECK(router.focused() == "root/a");
    CHECK(router.press(scene, 2, 35, 5).size() == 3);
    auto release = router.release(scene, 1, 5, 5);
    CHECK(release.size() == 2 && release.back().phase == input_phase::activate);
    CHECK(router.release(scene, 2, 5, 5).size() == 1);
    CHECK(router.navigate(scene, focus_direction::down).size() == 2 && router.focused() == "root/c");
    CHECK(router.text(scene, "hello").front().text == "hello");
    CHECK(router.press(scene, 3, 35, 35).size() == 1);
    scene.controls.pop_back();
    auto removed = router.reconcile(scene);
    CHECK(removed.size() == 2 && router.focused().empty());
    CHECK(router.release(scene, 3, 35, 35).empty());

    value doc;
    std::string error;
    CHECK(value::Parse(R"({
        "namespace":"observatory",
        "dial":{"type":"button","focus_enabled":true,"anchor_from":"top_left","anchor_to":"top_left","size":[40,20],
            "button_mappings":[
                {"from_button_id":"button.menu_ok","to_button_id":"button.pad_confirm","mapping_type":"focused",
                    "input_mode_condition":"gamepad"},
                {"from_button_id":"button.menu_ok","to_button_id":"button.confirm","mapping_type":"focused",
                    "input_mode_condition":"not_gamepad"},
                {"from_button_id":"button.menu_select","to_button_id":"button.pad_pointer","mapping_type":"pressed",
                    "input_mode_condition":"gamepad"},
                {"from_button_id":"button.menu_select","to_button_id":"button.note","mapping_type":"pressed",
                    "button_up_right_of_first_refusal":true},
                {"from_button_id":"button.menu_select","to_button_id":"button.ignored","mapping_type":"double_pressed","ignored":true},
                {"from_button_id":"button.menu_select","to_button_id":"button.gamepad","mapping_type":"double_pressed","input_mode_condition":"gamepad"},
                {"from_button_id":"button.menu_ok","to_button_id":"button.keyboard","mapping_type":"double_pressed"},
                {"from_button_id":"button.menu_select","to_button_id":"button.mark","mapping_type":"double_pressed","input_mode_condition":"not_gamepad"}
            ]},
        "board":{"type":"screen","controls":[
            {"east@dial":{}},{"west@dial":{"offset":[50,0]}},
            {"legend@dial":{"offset":[0,25],"button_mappings":[
                {"from_button_id":"button.menu_select","to_button_id":"button.read_legend","mapping_type":"pressed",
                    "input_mode_condition":"gamepad_and_not_gaze"}
            ]}}
        ]}
    })",
                       doc, error));
    context ctx;
    auto board = ctx.create_document(doc, "observatory.board");
    const auto& dials = board.layout({100, 100});
    const auto action = [](const std::vector<input_event>& events, input_phase phase) {
        const auto found = std::ranges::find(events, phase, &input_event::phase);
        return found == events.end() ? std::string() : found->action;
    };
    using namespace std::chrono;
    const steady_clock::time_point start{};
    input_router clicks;
    CHECK(clicks.activate(dials).empty());
    CHECK(action(clicks.press(dials, 1, 5, 5, start), input_phase::press) == "button.note");
    const auto first = clicks.release(dials, 1, 5, 5);
    CHECK(action(first, input_phase::release) == "button.note");
    CHECK(action(first, input_phase::activate) == "button.note");
    CHECK(action(clicks.activate(dials), input_phase::activate) == "button.confirm");
    CHECK(action(clicks.activate(dials, input_device::gamepad), input_phase::activate) ==
          "button.pad_confirm");
    CHECK(action(clicks.press(dials, 1, 14, 5, start + milliseconds(499)), input_phase::press) ==
          "button.mark");
    const auto second = clicks.release(dials, 1, 14, 5);
    CHECK(action(second, input_phase::release) == "button.mark");
    CHECK(action(second, input_phase::activate) == "button.mark");
    CHECK(action(clicks.press(dials, 1, 14, 5, start + milliseconds(510)), input_phase::press) ==
          "button.note");
    clicks.release(dials, 1, 14, 5);
    CHECK(action(clicks.press(dials, 1, 24, 5, start + milliseconds(600)), input_phase::press) ==
          "button.note");
    clicks.release(dials, 1, 24, 5);
    CHECK(action(clicks.press(dials, 1, 24, 5, start + milliseconds(1100)), input_phase::press) ==
          "button.note");
    clicks.release(dials, 1, 24, 5);
    CHECK(action(clicks.press(dials, 1, 55, 5, start + milliseconds(1120)), input_phase::press) ==
          "button.note");
    clicks.release(dials, 1, 55, 5);
    CHECK(action(clicks.press(dials, 1, 24, 5, start + milliseconds(1150)), input_phase::press) ==
          "button.mark");
    const auto outside = clicks.release(dials, 1, 45, 5);
    CHECK(action(outside, input_phase::activate).empty());
    CHECK(action(outside, input_phase::release).empty());
    CHECK(action(clicks.press(dials, 1, 14, 5, start + seconds(2)), input_phase::press) == "button.note");
    const auto refused = clicks.release(dials, 1, 45, 5);
    CHECK(action(refused, input_phase::release) == "button.note");
    CHECK(action(refused, input_phase::activate).empty());

    CHECK(action(clicks.activate(dials, input_device::gamepad_and_mouse), input_phase::activate) ==
          "button.pad_confirm");
    for (const auto mode : {input_mode::gamepad_and_mouse, input_mode::gamepad, input_mode::touch,
                            input_mode::motion_controller, input_mode::none, input_mode::keyboard_mouse}) {
        CHECK(board.set_input_mode(mode));
        const auto& inputFrame = board.layout({100, 100});
        CHECK(inputFrame.mode == mode);
        const bool pad = mode == input_mode::gamepad || mode == input_mode::gamepad_and_mouse;
        input_router pointing;
        CHECK(action(pointing.press(inputFrame, 1, 5, 5, start), input_phase::press) ==
              (pad ? "button.pad_pointer" : "button.note"));
        CHECK(action(pointing.release(inputFrame, 1, 5, 5), input_phase::release) ==
              (pad ? "button.pad_pointer" : "button.note"));
        CHECK(action(pointing.activate(inputFrame), input_phase::activate) ==
              (pad ? "button.pad_confirm" : "button.confirm"));
        CHECK(action(pointing.press(inputFrame, 1, 5, 5, start + milliseconds(200)), input_phase::press) ==
              (pad ? "button.gamepad" : "button.mark"));
        pointing.release(inputFrame, 1, 5, 5);
        CHECK(action(pointing.press(inputFrame, 1, 5, 30, start + seconds(1)), input_phase::press) ==
              "button.read_legend");
    }

    CHECK(value::Parse(R"JSON({
        "namespace":"workshop",
        "switch":{"type":"toggle","focus_enabled":true,"anchor_from":"top_left","anchor_to":"top_left","size":[30,18],
            "$directional|default":true,"enable_directional_toggling":"$directional",
            "toggle_on_button":"button.supply_on","toggle_off_button":"button.supply_off",
            "button_mappings":[
                {"from_button_id":"button.menu_left","to_button_id":"button.supply_off","mapping_type":"pressed",
                    "ignored":"(not $directional)","input_mode_condition":"gamepad"},
                {"from_button_id":"button.menu_right","to_button_id":"button.supply_on","mapping_type":"pressed",
                    "ignored":"(not $directional)","input_mode_condition":"gamepad"},
                {"from_button_id":"button.menu_ok","to_button_id":"button.supply_on","mapping_type":"focused"}
            ]},
        "bench":{"type":"screen","controls":[
            {"lamp@switch":{"bindings":[{"binding_name":"#lamp","binding_name_override":"#toggle_state"}]}},
            {"socket@switch":{"offset":[40,0],"$directional":false}},
            {"front@switch":{"offset":[0,25],"radio_toggle_group":true,"toggle_name":"fixtures"}},
            {"rear@switch":{"offset":[40,25],"enable_directional_toggling":1,
                "radio_toggle_group":true,"toggle_name":"fixtures"}},
            {"meter":{"type":"panel","bindings":[{"binding_name":"#lamp"}]}}
        ]}
    })JSON",
                       doc, error));
    auto workshop = ctx.create_document(doc, "workshop.bench");
    const extent benchSize{100, 100};
    input_router switches;
    workshop.set<"#lamp">(false);
    const auto pickSwitch = [&](float x, float y) {
        workshop.apply_input(switches.press(workshop.layout(benchSize), 1, x, y));
        workshop.apply_input(switches.cancel(1));
    };
    const auto state = [&](std::string_view id, const char* property = "#toggle_state") {
        const auto& scene = workshop.layout(benchSize);
        const auto node = std::ranges::find(scene.controls, id, &control::id);
        const auto* entry = node == scene.controls.end() ? nullptr : node->property_bag.Find(property);
        return entry && entry->BoolOr(false);
    };
    const auto direction = [&](focus_direction next) {
        auto events = switches.navigate(workshop.layout(benchSize), next);
        workshop.apply_input(events);
        return events;
    };
    pickSwitch(5, 5);
    CHECK(action(direction(focus_direction::right), input_phase::change).empty());
    CHECK(switches.focused().ends_with("/socket") && !state("lamp"));
    workshop.set_input_mode(input_mode::gamepad_and_mouse);
    pickSwitch(5, 5);
    const auto turnOn = direction(focus_direction::right);
    CHECK(turnOn.size() == 1 && turnOn[0].phase == input_phase::change && turnOn[0].data.BoolOr(false));
    CHECK(turnOn[0].source_button == "button.menu_right" && turnOn[0].action == "button.supply_on");
    CHECK(state("lamp") && state("meter", "#lamp") && switches.focused().ends_with("/lamp"));
    workshop.apply_input(switches.activate(workshop.layout(benchSize)));
    CHECK(state("lamp"));
    CHECK(action(direction(focus_direction::right), input_phase::change).empty());
    CHECK(switches.focused().ends_with("/socket"));
    workshop.apply_input(switches.activate(workshop.layout(benchSize)));
    CHECK(!state("socket"));
    pickSwitch(5, 5);
    CHECK(action(direction(focus_direction::left), input_phase::change) == "button.supply_off");
    CHECK(!state("lamp") && !state("meter", "#lamp"));
    CHECK(state("front") && !state("rear"));
    pickSwitch(45, 28);
    CHECK(action(direction(focus_direction::right), input_phase::change) == "button.supply_on");
    CHECK(!state("front") && state("rear"));
    const auto retain = direction(focus_direction::left);
    CHECK(retain.size() == 1 && retain[0].phase == input_phase::change && retain[0].data.BoolOr(false));
    CHECK(state("rear") && switches.focused().ends_with("/rear"));

    const auto stick = [&](float horizontal, float vertical, unsigned source = 0) {
        auto events = switches.stick(workshop.layout(benchSize), horizontal, vertical, source);
        workshop.apply_input(events);
        return events;
    };
    const auto analogRadio = stick(-1, 0);
    CHECK(analogRadio.size() == 1 && analogRadio[0].phase == input_phase::change &&
          analogRadio[0].data.BoolOr(false) && state("rear"));
    pickSwitch(45, 5);
    CHECK(stick(1, 0).empty() && !state("socket"));
    pickSwitch(5, 5);
    CHECK(stick(.8f, 0).empty() && stick(-.8f, 0).empty());
    CHECK(stick(.9f, -.9f).empty() && stick(-.9f, 1).empty());
    CHECK(stick(1, 0, 1).empty());
    CHECK(stick(std::numeric_limits<float>::quiet_NaN(), 0).empty());
    CHECK(stick(1, std::numeric_limits<float>::infinity()).empty() && !state("lamp"));
    const auto analogOn = stick(.8001f, -.8f);
    CHECK(analogOn.size() == 1 && analogOn[0].phase == input_phase::change && analogOn[0].data.BoolOr(false));
    CHECK(analogOn[0].property == "#toggle_state" && analogOn[0].action.empty() &&
          analogOn[0].source_button.empty());
    CHECK(state("lamp") && state("meter", "#lamp") && switches.focused().ends_with("/lamp"));
    CHECK(stick(1, 0).empty() && stick(0, 0).empty() && state("lamp"));
    const auto analogOff = stick(-.8001f, .8f);
    CHECK(analogOff.size() == 1 && analogOff[0].phase == input_phase::change &&
          !analogOff[0].data.BoolOr(true));
    CHECK(!state("lamp") && !state("meter", "#lamp"));

    CHECK(value::Parse(R"({
        "namespace":"weather_station",
        "page":{"type":"screen","property_bag_for_children":{"#toggle_state":true},"controls":[
            {"rain":{"type":"toggle","anchor_from":"top_left","anchor_to":"top_left","size":[30,18],
                "focus_enabled":true,"toggle_default_state":false,"toggle_on_hover":true,
                "property_bag":{"#toggle_state":true,"#toggle_on_hover":false},
                "bindings":[
                    {"binding_name":"#rain_mode","binding_name_override":"#toggle_state"},
                    {"binding_name":"#hover_enabled","binding_name_override":"#toggle_on_hover"}],
                "button_mappings":[
                    {"to_button_id":"button.preview","mapping_type":"pressed"},
                    {"to_button_id":"button.inspect","mapping_type":"pressed"}]}},
            {"wind":{"type":"toggle","anchor_from":"top_left","anchor_to":"top_left","size":[30,18],
                "offset":[40,0],"toggle_default_state":true,"property_bag":{"#toggle_state":false}}},
            {"quiet":{"type":"toggle","anchor_from":"top_left","anchor_to":"top_left","size":[30,18],
                "offset":[0,25]}},
            {"integer":{"type":"toggle","anchor_from":"top_left","anchor_to":"top_left","size":[30,18],
                "offset":[40,25],"toggle_default_state":1}},
            {"decimal":{"type":"toggle","anchor_from":"top_left","anchor_to":"top_left","size":[30,18],
                "offset":[40,50],"toggle_default_state":1.0}}
        ]}
    })",
                       doc, error));
    auto weather = ctx.create_document(doc, "weather_station.page");
    const auto reading = [&](std::string_view id, const char* property = "#toggle_state") {
        const auto& scene = weather.layout(benchSize);
        const auto node = std::ranges::find(scene.controls, id, &control::id);
        const auto* entry = node == scene.controls.end() ? nullptr : node->property_bag.Find(property);
        return entry ? *entry : value();
    };
    CHECK(reading("rain").IsBool() && !reading("rain").boolean);
    CHECK(reading("wind").BoolOr(false));
    CHECK(!reading("quiet").BoolOr(true));
    CHECK(reading("integer").BoolOr(false) && !reading("decimal").BoolOr(true));
    CHECK(reading("rain", "#toggle_on_hover").BoolOr(false));
    input_router forecast;
    weather.apply_input(forecast.navigate(weather.layout(benchSize), focus_direction::next));
    CHECK(!reading("rain").BoolOr(true));
    const auto showForecast = forecast.move(weather.layout(benchSize), 1, 5, 5);
    CHECK(showForecast.size() == 2 && showForecast[0].phase == input_phase::hover_enter);
    weather.apply_input(showForecast);
    CHECK(reading("rain").BoolOr(false));
    CHECK(forecast.move(weather.layout(benchSize), 1, 6, 6).empty());
    weather.apply_input(forecast.leave());
    CHECK(reading("rain").BoolOr(false));
    weather.apply_input(forecast.move(weather.layout(benchSize), 1, 5, 5));
    CHECK(!reading("rain").BoolOr(true));
    weather.apply_input(forecast.leave());
    weather.set<"#rain_mode">(true);
    weather.set<"#hover_enabled">(false);
    CHECK(reading("rain").BoolOr(false) && !reading("rain", "#toggle_on_hover").BoolOr(true));
    weather.apply_input(forecast.move(weather.layout(benchSize), 1, 5, 5));
    CHECK(reading("rain").BoolOr(false));

    CHECK(value::Parse(R"({
        "namespace":"guide",
        "map":{"type":"screen","controls":[
            {"marker":{"type":"button","anchor_from":"top_left","anchor_to":"top_left","size":[30,20],
                "enabled":"#ready","focus_enabled":true,"button_mappings":[
                    {"to_button_id":"button.announce","mapping_type":"pressed"},
                    {"from_button_id":"","to_button_id":"button.refresh","mapping_type":"pressed",
                        "input_mode_condition":"gamepad"},
                    {"from_button_id":"button.menu_select","to_button_id":"button.open","mapping_type":"pressed"},
                    {"from_button_id":"any","to_button_id":"button.key","mapping_type":"pressed"},
                    {"to_button_id":"button.global","mapping_type":"global"},
                    {"to_button_id":"button.ignored","mapping_type":"pressed","ignored":true},
                    {"to_button_id":"","mapping_type":"pressed"}]}},
            {"plain":{"type":"button","anchor_from":"top_left","anchor_to":"top_left",
                "offset":[50,0],"size":[30,20],"focus_enabled":true,"button_id":"button.plain","button_mappings":[
                    {"from_button_id":"button.menu_ok","to_button_id":"button.global_confirm","mapping_type":"global"}]}},
            {"listener":{"type":"panel","anims":{"anim_type":"wait","duration":1,
                "play_event":"button.announce","start_event":"announcing"}}}
        ]}
    })",
                       doc, error));
    auto guide = ctx.create_document(doc, "guide.map");
    guide.set<"#ready">(true);
    input_router hover;
    auto entered = hover.move(guide.layout({100, 100}), 3, 5, 5);
    CHECK(entered.size() == 2);
    CHECK(entered[0].phase == input_phase::hover_enter && entered[0].action == "button.announce");
    CHECK(entered[1].phase == input_phase::hover_enter && entered[1].action == "button.refresh");
    CHECK(entered[0].pointer == 3 && entered[1].x == 5 && entered[1].y == 5);
    guide.apply_input(entered);
    const auto& hovered = guide.layout({100, 100});
    CHECK(hovered.controls[1].property_bag.Find("#hovered")->BoolOr(false));
    const auto notices = guide.take_animation_notifications();
    CHECK(notices.events.size() == 1 && notices.events.front().name == "announcing");
    CHECK(hover.move(hovered, 3, 10, 5).empty());
    const auto transitioned = hover.move(hovered, 3, 55, 5);
    CHECK(transitioned.size() == 3);
    CHECK(transitioned[0].phase == input_phase::hover_leave && transitioned[0].action == "button.announce");
    CHECK(transitioned[1].phase == input_phase::hover_leave && transitioned[1].action == "button.refresh");
    CHECK(transitioned[1].pointer == 3 && transitioned[1].x == 55 && transitioned[1].y == 5);
    CHECK(transitioned[2].phase == input_phase::hover_enter && transitioned[2].action.empty());
    input_router keys;
    keys.navigate(hovered, focus_direction::next);
    keys.navigate(hovered, focus_direction::next);
    CHECK(action(keys.activate(hovered), input_phase::activate) == "button.global_confirm");
    guide.apply_input(transitioned);
    CHECK(!guide.layout({100, 100}).controls[1].property_bag.Find("#hovered")->BoolOr(false));
    CHECK(guide.take_animation_notifications().events.empty());
    CHECK(hover.move(guide.layout({100, 100}), 3, 5, 5).size() == 3);
    const auto left = hover.leave();
    CHECK(left.size() == 2 && left[0].action == "button.announce" && left[1].action == "button.refresh");
    CHECK(left[0].phase == input_phase::hover_leave && left[0].x == 5 && left[0].pointer == 3);
    CHECK(hover.leave().empty());
    CHECK(hover.move(guide.layout({100, 100}), 3, 5, 5).size() == 2);
    guide.set<"#ready">(false);
    const auto disabled = hover.reconcile(guide.layout({100, 100}));
    CHECK(disabled.size() == 2 && disabled[0].action == "button.announce" &&
          disabled[1].action == "button.refresh");
    CHECK(hover.leave().empty());

    CHECK(value::Parse(R"({
        "namespace":"logbook",
        "entry":{"type":"edit_box","focus_enabled":true,"anchor_from":"top_left","anchor_to":"top_left","size":[40,20],
            "button_mappings":[
                {"from_button_id":"button.menu_select","to_button_id":"button.place_caret",
                    "mapping_type":"pressed","handle_select":true,"handle_deselect":true},
                {"from_button_id":"button.menu_ok","to_button_id":"button.edit",
                    "mapping_type":"focused"}
            ]},
        "page":{"type":"screen","controls":[
            {"entry@entry":{"enabled":"#entry_available","text_box_name":"log.title"}},
            {"sticky@entry":{"offset":[0,25],"can_be_deselected":false,"text_box_name":"log.locked"}},
            {"passive@entry":{"offset":[0,50],"button_mappings":[
                {"from_button_id":"button.menu_select","to_button_id":"button.inspect",
                    "mapping_type":"pressed","handle_select":false,"handle_deselect":false}
            ]}}
        ]},
        "indexed@entry":{"text_box_name":"log.row","text_edit_box_grid_collection_name":"entries",
            "property_bag":{"#property_field":"Rain"}},
        "rows_page":{"type":"screen","controls":[
            {"rows":{"type":"grid","size":[80,20],"grid_dimensions":[2,1],
                "grid_item_template":"logbook.indexed","collection_name":"entries"}}
        ]}
    })",
                       doc, error));
    auto logbook = ctx.create_document(doc, "logbook.page");
    logbook.set<"#entry_available">(true);
    const extent size{100, 100};
    input_router editor;
    const auto selected = [&](std::size_t i) {
        const auto* value = logbook.layout(size).controls[i].property_bag.Find("#text_edit_selected");
        return value && value->BoolOr(false);
    };
    CHECK(!selected(1));
    const auto begin = editor.press(logbook.layout(size), 1, 5, 5);
    CHECK(begin.back().source_button == "button.menu_select" && begin.back().interacted);
    CHECK(begin.back().handle_select && begin.back().handle_deselect);
    const auto opened = logbook.apply_input_and_collect(begin);
    CHECK(opened.size() == 1 && opened[0].phase == input_phase::text_selection);
    CHECK(opened[0].action == "log.title" && opened[0].path == editor.focused());
    CHECK(opened[0].property == "#text_edit_selected" && opened[0].data.BoolOr(false));
    CHECK(selected(1));
    const auto end = editor.release(logbook.layout(size), 1, 5, 5);
    CHECK(end.front().source_button == "button.menu_select" && !end.front().interacted);
    CHECK(end.front().handle_select && end.front().handle_deselect);
    CHECK(end.back().phase == input_phase::activate && end.back().source_button == "button.menu_select" &&
          !end.back().interacted);
    logbook.apply_input(end);
    CHECK(selected(1));
    CHECK(logbook.apply_input_and_collect(editor.press(logbook.layout(size), 1, 5, 5)).empty());
    logbook.apply_input(editor.release(logbook.layout(size), 1, 5, 5));
    CHECK(selected(1));
    const auto finish = editor.activate(logbook.layout(size), input_device::gamepad);
    CHECK(finish.front().source_button == "button.menu_ok" && finish.front().interacted);
    CHECK(finish.front().handle_select && finish.front().handle_deselect);
    const auto closed = logbook.apply_input_and_collect(finish);
    CHECK(closed.size() == 1 && closed[0].phase == input_phase::text_selection);
    CHECK(closed[0].action == "log.title" && !closed[0].data.BoolOr(true));
    CHECK(!selected(1));
    logbook.apply_input(editor.activate(logbook.layout(size)));
    CHECK(selected(1));
    const auto switched = logbook.apply_input_and_collect(editor.press(logbook.layout(size), 1, 5, 30));
    CHECK(switched.size() == 2 && switched[0].phase == input_phase::text_selection &&
          switched[1].phase == input_phase::text_selection);
    CHECK(switched[0].action == "log.title" && !switched[0].data.BoolOr(true));
    CHECK(switched[1].action == "log.locked" && switched[1].data.BoolOr(false));
    logbook.apply_input(editor.release(logbook.layout(size), 1, 5, 30));
    CHECK(!selected(1) && selected(2));
    logbook.apply_input(editor.activate(logbook.layout(size)));
    CHECK(selected(2));
    const auto passive = editor.press(logbook.layout(size), 1, 5, 55);
    CHECK(passive.back().action == "button.inspect");
    CHECK(!passive.back().handle_select && !passive.back().handle_deselect);
    CHECK(logbook.apply_input_and_collect(passive).empty());
    CHECK(!selected(3));
    logbook.apply_input(editor.press(logbook.layout(size), 2, 5, 5));
    CHECK(selected(1));
    logbook.set<"#entry_available">(false);
    logbook.apply_input(editor.reconcile(logbook.layout(size)));
    CHECK(!selected(1));

    auto rows = ctx.create_document(doc, "logbook.rows_page");
    rows.set_collection("entries", {{}, {}});
    const auto& rowScene = rows.layout(size);
    const auto secondRow = std::ranges::find_if(rowScene.controls, [](const auto& node) {
        return node.type == "edit_box" && node.index == 1;
    });
    CHECK(secondRow != rowScene.controls.end());
    input_router rowEditor;
    const auto rowPress = rowEditor.press(rowScene, 1, secondRow->bounds.x + 2, secondRow->bounds.y + 2);
    const auto rowSelection = rows.apply_input_and_collect(rowPress);
    CHECK(rowSelection.size() == 1 && rowSelection[0].action == "log.row");
    CHECK(rowSelection[0].collection == "entries" && rowSelection[0].index == 1);
    const auto rowSubmit = rowEditor.enter(rows.layout(size));
    CHECK(rowSubmit.size() == 1 && rowSubmit[0].phase == input_phase::text_submit);
    CHECK(rowSubmit[0].collection == "entries" && rowSubmit[0].index == 1 && rowSubmit[0].text == "Rain");

    CHECK(value::Parse(R"({
        "namespace":"dispatch_note",
        "field":{"type":"edit_box","focus_enabled":true,"anchor_from":"top_left","anchor_to":"top_left","size":[40,16]},
        "page":{"type":"screen","controls":[
            {"note@field":{"max_length":3,"enabled_newline":true,"text_type":"NumberChars",
                "property_bag":{"#property_field":"A"}}},
            {"heading@field":{"max_length":4,"enabled_newline":false,"offset":[0,20],
                "text_box_name":"dispatch.subject","button_mappings":[
                    {"from_button_id":"button.menu_select","to_button_id":"button.edit","mapping_type":"pressed"},
                    {"from_button_id":"button.menu_ok","to_button_id":"button.send","mapping_type":"focused"}]}},
            {"absent@field":{"offset":[0,40]}},
            {"decimal@field":{"max_length":3.0,"offset":[0,60]}},
            {"old_value@field":{"max_length":1,"offset":[0,80],
                "property_bag":{"#property_field":"Rain"}}}
        ]}
    })",
                       doc, error));
    auto note = ctx.create_document(doc, "dispatch_note.page");
    input_router typing;
    const auto pick = [&](float y) {
        note.apply_input(typing.press(note.layout(size), 1, 5, y));
        note.apply_input(typing.release(note.layout(size), 1, 5, y));
    };
    const auto type = [&](std::string_view text) {
        note.apply_input(typing.text(note.layout(size), text));
    };
    const auto content = [&](std::size_t i) {
        return note.layout(size).controls[i].text;
    };
    pick(5);
    const auto newline = typing.enter(note.layout(size));
    CHECK(newline.size() == 1 && newline[0].phase == input_phase::text && newline[0].text == "\n");
    note.apply_input(newline);
    CHECK(content(1) == "A\n");
    note.apply_input(typing.backspace(note.layout(size)));
    type("\xF0\x9F\x8C\x99"
         "BC");
    CHECK(content(1) == "A");
    type("\n\xF0\x9F\x8C\x99");
    CHECK(content(1) == "A\n\xF0\x9F\x8C\x99");
    type("\b");
    CHECK(content(1) == "A\n");
    note.apply_input(typing.replace_text(note.layout(size), "B\xF0\x9F\x8C\x99"
                                                            "CDE"));
    CHECK(content(1) == "B\xF0\x9F\x8C\x99"
                        "C");
    note.apply_input(typing.replace_text(note.layout(size), ""));
    CHECK(content(1).empty());
    pick(25);
    type("D");
    for (const auto& submission : {typing.enter(note.layout(size)), typing.text(note.layout(size), "\rX")}) {
        CHECK(submission.size() == 1 && submission[0].phase == input_phase::text_submit);
        CHECK(submission[0].path == typing.focused() && submission[0].action == "dispatch.subject");
        CHECK(submission[0].text == "D" && submission[0].source_button.empty());
        note.apply_input(submission);
    }
    CHECK(content(2) == "D");
    CHECK(note.layout(size).controls[2].property_bag.Find("#text_edit_selected")->BoolOr(false));
    pick(45);
    type("E");
    CHECK(content(3).empty());
    const auto unnamed = typing.enter(note.layout(size));
    CHECK(unnamed.size() == 1 && unnamed[0].phase == input_phase::text_submit);
    CHECK(unnamed[0].action.empty() && unnamed[0].text.empty());
    pick(65);
    type("F");
    CHECK(content(4).empty());
    pick(85);
    note.apply_input(typing.backspace(note.layout(size)));
    CHECK(content(5) == "Rai");

    CHECK(value::Parse(R"({
        "namespace":"postcard",
        "field":{"type":"edit_box","focus_enabled":true,"anchor_from":"top_left","anchor_to":"top_left","size":[40,20],
            "text_control":"inscription","max_length":30,"constrain_to_rect":true,"enabled_newline":true,
            "controls":[{"inscription":{"type":"label","size":[18.9,18],"font_type":"MinecraftTen",
                "font_scale_factor":0.5,"font_size":"large"}}]},
        "page":{"type":"screen","controls":[
            {"front@field":{}},
            {"reverse@field":{"offset":[0,25],"constrain_to_rect":false}},
            {"unlinked@field":{"offset":[0,50],"text_control":"missing"}}
        ]}
    })",
                       doc, error));
    auto postcard = ctx.create_document(doc, "postcard.page");
    services metrics;
    metrics.resolveFont = [](font_kind kind) {
        return kind == font_kind::Ten ? font_kind::Seven : kind;
    };
    metrics.textWidth = [](const std::string& text, float scale, font_kind kind) {
        return static_cast<float>(text.size()) * scale * (kind == font_kind::Seven ? 6.1f : 20.0f);
    };
    metrics.lineHeight = [](float scale, font_kind kind) {
        return scale * (kind == font_kind::Seven ? 9.0f : 20.0f);
    };
    postcard.set_services(std::move(metrics));
    input_router letter;
    const auto select_field = [&](float y) {
        postcard.apply_input(letter.press(postcard.layout(size), 1, 5, y));
        postcard.apply_input(letter.release(postcard.layout(size), 1, 5, y));
    };
    const auto type_field = [&](std::string_view text) {
        postcard.apply_input(letter.text(postcard.layout(size), text));
    };
    select_field(5);
    type_field("12345");
    CHECK(postcard.layout(size).controls[1].text.empty());
    type_field("1234");
    CHECK(postcard.layout(size).controls[1].text == "1234");
    CHECK(postcard.layout(size).controls[2].lines == std::vector<std::string>({"12", "34"}));
    type_field("\n");
    CHECK(postcard.layout(size).controls[1].text == "1234");
    postcard.apply_input(letter.replace_text(postcard.layout(size), "ABCDE"));
    CHECK(postcard.layout(size).controls[1].text == "ABCD");
    postcard.apply_input(letter.replace_text(postcard.layout(size), "A\nB"));
    CHECK(postcard.layout(size).controls[1].text == "A\nB");
    select_field(30);
    type_field("12345");
    CHECK(postcard.layout(size).controls[3].text == "12345");
    select_field(55);
    type_field("A");
    CHECK(postcard.layout(size).controls[5].text.empty());

    CHECK(value::Parse(R"({
        "namespace":"caption_card",
        "field":{"type":"edit_box","focus_enabled":true,"anchor_from":"top_left","anchor_to":"top_left",
            "size":[30,20],"max_length":20,"text_control":"caption","constrain_to_rect":true,
            "controls":[{"caption":{"type":"label","size":[12,19]}}]},
        "page":{"type":"screen","controls":[{"field@field":{}}]}
    })",
                       doc, error));
    auto caption_card = ctx.create_document(doc, "caption_card.page");
    input_router caption_input;
    caption_card.apply_input(caption_input.press(caption_card.layout(size), 1, 5, 5));
    caption_card.apply_input(caption_input.release(caption_card.layout(size), 1, 5, 5));
    caption_card.apply_input(caption_input.text(caption_card.layout(size), "AB"));
    CHECK(caption_card.layout(size).controls[1].text == "AB");
    caption_card.apply_input(caption_input.text(caption_card.layout(size), "C"));
    CHECK(caption_card.layout(size).controls[1].text == "AB");

    CHECK(value::Parse(R"JSON({
        "namespace":"ledger",
        "page":{"type":"screen","controls":[
            {"entry":{"type":"edit_box","anchor_from":"top_left","anchor_to":"top_left",
                "focus_enabled":true,
                "size":[60,20],"max_length":10,"text_control":"amount",
                "place_holder_control":"hint","place_holder_text_hover_color":[0,1,0],
                "button_mappings":[{"from_button_id":"button.menu_select","to_button_id":"button.edit",
                    "mapping_type":"pressed"}],"controls":[
                    {"amount":{"type":"label","text":"#caption","bindings":[
                        {"binding_name":"#amount","binding_name_override":"#caption"}]}},
                    {"container":{"type":"panel","controls":[
                        {"hint":{"type":"label","text":"Amount","color":[1,0,0,1]}}
                    ],"bindings":[{"binding_type":"view","source_control_name":"amount",
                        "resolve_sibling_scope":true,"source_property_name":"(#caption = '')",
                        "target_property_name":"#visible"}]}}
                ]}},
            {"summary":{"type":"label","focus_enabled":true,"size":[30,10],"text":"#amount",
                "bindings":[{"binding_name":"#amount"}]}}
        ]}
    })JSON",
                       doc, error));
    auto ledger = ctx.create_document(doc, "ledger.page");
    const auto find = [&](std::string_view id) -> const control* {
        const auto& scene = ledger.layout(size);
        const auto item = std::ranges::find(scene.controls, id, &control::id);
        return item == scene.controls.end() ? nullptr : &*item;
    };
    input_router field;
    ledger.set<"#amount">("");
    CHECK(find("hint") && find("hint")->properties.Find("color")->array[0].number == 1);
    ledger.apply_input(field.move(ledger.layout(size), 1, 5, 5));
    CHECK(find("hint") && find("hint")->properties.Find("color")->array[1].number == 1);
    ledger.apply_input(field.leave());
    CHECK(find("hint") && find("hint")->properties.Find("color")->array[0].number == 1);
    ledger.apply_input(field.press(ledger.layout(size), 1, 5, 5));
    ledger.apply_input(field.release(ledger.layout(size), 1, 5, 5));
    CHECK(!find("hint"));
    ledger.set<"#amount">("12");
    CHECK(find("entry")->text == "12" && !find("hint"));
    ledger.apply_input(field.text(ledger.layout(size), "3"));
    CHECK(find("entry")->text == "123" && find("summary")->text == "123");
    ledger.set<"#amount">("41");
    CHECK(find("entry")->text == "41" && find("summary")->text == "41");
    ledger.apply_input(field.replace_text(ledger.layout(size), ""));
    CHECK(find("summary")->text.empty() && !find("hint"));
    ledger.apply_input(field.navigate(ledger.layout(size), focus_direction::next));
    CHECK(find("hint") && find("summary")->text.empty());
    std::cout << "Pointer routing checks passed\n";
}
