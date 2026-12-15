#include <jsonui/jsonui.hpp>

#include <iostream>
#include <tuple>

using namespace jsonui;

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            std::cerr << __LINE__ << ": " #condition "\n";                                                   \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

namespace {

control node(std::string path, rect bounds, std::string type = "button", std::size_t parent = no_control) {
    control result;
    result.id = path.substr(path.find_last_of('/') + 1);
    result.path = std::move(path);
    result.type = std::move(type);
    result.parent_index = parent;
    result.bounds = bounds;
    result.clip = {0, 0, 300, 200};
    result.properties = value::MakeObject();
    if (result.type == "button")
        result.properties.Set("focus_enabled", value(true));
    return result;
}

}

int main() {
    frame scene;
    scene.viewport = {300, 200};
    scene.controls.push_back(node("root", {0, 0, 300, 200}, "screen"));
    scene.controls.push_back(node("root/group", {0, 0, 100, 60}, "panel", 0));
    scene.controls.push_back(node("root/group/one", {0, 0, 20, 20}, "button", 1));
    scene.controls.push_back(node("root/group/two", {30, 0, 20, 20}, "button", 1));
    scene.controls.push_back(node("root/outside", {120, 0, 20, 20}, "button", 0));
    scene.controls[4].properties.Set("focus_container", value(true));
    scene.controls[2].properties.Set("focus_identifier", value("one"));
    scene.controls[3].properties.Set("default_focus_precedence", value(4));
    input_router router;
    router.navigate(scene, focus_direction::next);
    CHECK(router.focused() == "root/group/two");
    scene.controls[1].properties.Set("focus_container", value(true));
    scene.controls[1].properties.Set("focus_navigation_mode_right", value("contained"));
    scene.controls[1].properties.Set("focus_wrap_enabled", value(false));
    CHECK(router.navigate(scene, focus_direction::right).empty());
    scene.controls[1].properties.Set("focus_wrap_enabled", value(true));
    scene.controls[4].enabled = false;
    router.navigate(scene, focus_direction::right);
    CHECK(router.focused() == "root/group/one");
    scene.controls[4].enabled = true;
    scene.controls[1].properties.Set("focus_navigation_mode_right", value("stop"));
    router.navigate(scene, focus_direction::right);
    CHECK(router.focused() == "root/group/two");
    CHECK(router.navigate(scene, focus_direction::right).empty());
    scene.controls[1].properties.Set("focus_navigation_mode_right", value("custom"));
    auto routes = value::MakeArray();
    auto outside_route = value::MakeObject();
    outside_route.Set("focus_id_inside", value("outside"));
    routes.array.push_back(std::move(outside_route));
    scene.controls[1].properties.Set("focus_container_custom_right", std::move(routes));
    router.navigate(scene, focus_direction::right);
    CHECK(router.focused() == "root/outside");
    scene.controls[4].properties.Set("focus_change_left", value("one"));
    router.navigate(scene, focus_direction::left);
    CHECK(router.focused() == "root/group/one");
    scene.controls[2].properties.Set("focus_change_right", value("FOCUS_OVERRIDE_STOP"));
    CHECK(router.navigate(scene, focus_direction::right).empty());

    auto modal = node("root/modal", {200, 50, 100, 100}, "panel", 0);
    modal.layer = 100;
    modal.properties.Set("modal", value(true));
    scene.controls.push_back(std::move(modal));
    auto accept = node("root/modal/accept", {210, 60, 30, 20}, "button", 5);
    accept.layer = 101;
    scene.controls.push_back(std::move(accept));
    CHECK(scene.hit_test(5, 5) == nullptr);
    router.navigate(scene, focus_direction::next);
    CHECK(router.focused() == "root/modal/accept");
    CHECK(router.press(scene, 1, 5, 5).empty());
    CHECK(router.press(scene, 1, 215, 65).size() == 1);
    scene.controls.resize(5);
    auto released = router.reconcile(scene);
    CHECK(released.size() == 2 && router.focused().empty());
    CHECK(router.release(scene, 1, 215, 65).empty());

    value doc;
    std::string error;
    CHECK(value::Parse(R"({
        "namespace":"routes",
        "page":{"type":"screen","controls":[
            {"source":{"type":"button","focus_enabled":true,"size":[20,20],"offset":[-80,0],"bindings":[
                {"binding_name":"#priority","binding_name_override":"#default_focus_precedence"},
                {"binding_name":"#route","binding_name_override":"#focus_change_right"}
            ]}},
            {"nearby":{"type":"button","focus_enabled":true,"size":[20,20],"offset":[-40,0]}},
            {"destination":{"type":"panel","size":[20,20],"bindings":[
                {"binding_name":"#active","binding_name_override":"#focus_enabled"},
                {"binding_name":"#identifier","binding_name_override":"#focus_identifier"}
            ]}}
        ]}
    })",
                       doc, error));
    context ctx;
    auto bound = ctx.create_document(std::move(doc), "routes.page");
    bound.set<"#priority">(8);
    bound.set<"#route">("chosen");
    bound.set<"#active">(true);
    bound.set<"#identifier">("chosen");
    input_router bound_router;
    bound_router.navigate(bound.layout({300, 200}), focus_direction::next);
    CHECK(bound_router.focused() == "page/source");
    bound_router.navigate(bound.layout({300, 200}), focus_direction::right);
    CHECK(bound_router.focused() == "page/destination");
    bound.set<"#active">(false);
    bound_router.navigate(bound.layout({300, 200}), focus_direction::next);
    CHECK(bound_router.focused() == "page/source");
    bound_router.navigate(bound.layout({300, 200}), focus_direction::right);
    CHECK(bound_router.focused() == "page/nearby");

    value priorities;
    CHECK(value::Parse(R"({
        "namespace":"priorities",
        "mixed":{"type":"screen","controls":[
            {"fraction":{"type":"button","focus_enabled":true,"size":[20,20],"default_focus_precedence":9.5}},
            {"real":{"type":"button","focus_enabled":true,"size":[20,20],"default_focus_precedence":9.0}},
            {"overflow":{"type":"button","focus_enabled":true,"size":[20,20],"default_focus_precedence":2147483648}},
            {"integer":{"type":"button","focus_enabled":true,"size":[20,20],"default_focus_precedence":2}}
        ]},
        "negative":{"type":"screen","controls":[
            {"button":{"type":"button","focus_enabled":true,"size":[20,20],"default_focus_precedence":-1}}
        ]},
        "tied":{"type":"screen","controls":[
            {"upper":{"type":"button","focus_enabled":true,"size":[20,20],"default_focus_precedence":2,
                "anchor_from":"top_left","anchor_to":"top_left","offset":[100,10]}},
            {"lower":{"type":"button","focus_enabled":true,"size":[140,20],"default_focus_precedence":2,
                "anchor_from":"top_left","anchor_to":"top_left","offset":[-100,11]}},
            {"same_origin":{"type":"button","focus_enabled":true,"size":[120,30],"default_focus_precedence":2,
                "anchor_from":"top_left","anchor_to":"top_left","offset":[-100,11]}}
        ]}
    })",
                       priorities, error));
    auto mixed = ctx.create_document(priorities, "priorities.mixed");
    input_router priority_router;
    priority_router.navigate(mixed.layout({300, 200}), focus_direction::next);
    CHECK(priority_router.focused() == "mixed/integer");

    auto negative = ctx.create_document(priorities, "priorities.negative");
    input_router negative_router;
    const auto negative_scene = negative.layout({300, 200});
    CHECK(negative_router.navigate(negative_scene, focus_direction::next).empty());
    CHECK(negative_router.focused().empty());
    negative_router.press(negative_scene, 1, 150, 100);
    CHECK(negative_router.focused() == "negative/button");

    auto tied = ctx.create_document(std::move(priorities), "priorities.tied");
    input_router narrow_router;
    narrow_router.navigate(tied.layout({160, 100}), focus_direction::next);
    CHECK(narrow_router.focused() == "tied/lower");
    input_router wide_router;
    wide_router.navigate(tied.layout({320, 100}), focus_direction::next);
    CHECK(wide_router.focused() == "tied/upper");

    value eligibility;
    CHECK(value::Parse(R"({
        "namespace":"eligibility",
        "choice":{"type":"button","size":[20,20],"anchor_from":"top_left","anchor_to":"top_left"},
        "page":{"type":"screen","controls":[
            {"pointer_only@choice":{"default_focus_precedence":5}},
            {"named@choice":{"offset":[30,0],"focus_identifier":"pickup","default_focus_precedence":5}},
            {"real@choice":{"offset":[60,0],"focus_enabled":1.0,"default_focus_precedence":5}},
            {"off@choice":{"offset":[0,25],"focus_enabled":0}},
            {"enabled@choice":{"offset":[30,25],"focus_enabled":true}},
            {"integer@choice":{"offset":[60,25],"focus_enabled":1}}
        ]}
    })",
                       eligibility, error));
    auto choices = ctx.create_document(std::move(eligibility), "eligibility.page");
    const auto& choice_scene = choices.layout({100, 60});
    input_router choice_router;
    CHECK(choice_router.press(choice_scene, 1, 5, 5).size() == 1 && choice_router.focused().empty());
    const auto pointer_release = choice_router.release(choice_scene, 1, 5, 5);
    CHECK(pointer_release.size() == 2 && pointer_release.back().phase == input_phase::activate);
    choice_router.navigate(choice_scene, focus_direction::next);
    CHECK(choice_router.focused() == "page/enabled");
    choice_router.navigate(choice_scene, focus_direction::next);
    CHECK(choice_router.focused() == "page/integer");
    choice_router.navigate(choice_scene, focus_direction::next);
    CHECK(choice_router.focused() == "page/enabled");

    value directional;
    CHECK(value::Parse(R"({
        "namespace":"directional",
        "key":{"type":"button","focus_enabled":true,"anchor_from":"top_left","anchor_to":"top_left"},
        "page":{"type":"screen","$magnet|default":true,"controls":[
            {"source@key":{"size":[20,20],"offset":[20,20],"default_focus_precedence":1,
                "focus_magnet_enabled":"$magnet"}},
            {"narrow@key":{"size":[8,20],"offset":[80,20]}},
            {"diagonal@key":{"size":[15,20],"offset":[45,44]}},
            {"wide@key":{"size":[156,20],"offset":[47,25]}}
        ]}
    })",
                       directional, error));
    auto direction_page = ctx.create_document(std::move(directional), "directional.page");
    for (const bool magnet : {true, false}) {
        direction_page.set_variable("$magnet", value(magnet));
        const auto& direction_scene = direction_page.layout({240, 100});
        input_router direction_router;
        direction_router.navigate(direction_scene, focus_direction::next);
        CHECK(direction_router.focused() == "page/source");
        direction_router.navigate(direction_scene, focus_direction::right);
        CHECK(direction_router.focused() == "page/wide");
        direction_router.navigate(direction_scene, focus_direction::left);
        CHECK(direction_router.focused() == "page/source");
    }

    value wrapping;
    CHECK(value::Parse(R"({
        "namespace":"wrapping",
        "key":{"type":"button","focus_enabled":true,"size":[20,20],
            "anchor_from":"top_left","anchor_to":"top_left"},
        "page":{"type":"screen","focus_wrap_enabled":false,"controls":[
            {"last@key":{"offset":[180,35],"default_focus_precedence":1}},
            {"leftmost@key":{"offset":[5,80]}},
            {"aligned@key":{"offset":[35,35]}}
        ]},
        "overrides":{"type":"screen","controls":[
            {"last@key":{"offset":[180,35],"default_focus_precedence":1,"focus_wrap_enabled":"$wrap"}},
            {"aligned@key":{"offset":[35,35]}}
        ]}
    })",
                       wrapping, error));
    auto defaults = ctx.create_document(wrapping, "wrapping.page");
    const auto& default_scene = defaults.layout({220, 110});
    input_router wrap_router;
    wrap_router.navigate(default_scene, focus_direction::next);
    CHECK(wrap_router.focused() == "page/last");
    wrap_router.navigate(default_scene, focus_direction::right);
    CHECK(wrap_router.focused() == "page/aligned");
    wrap_router.press(default_scene, 1, 10, 85);
    CHECK(wrap_router.focused() == "page/leftmost");
    wrap_router.navigate(default_scene, focus_direction::left);
    CHECK(wrap_router.focused() == "page/last");

    auto overrides = ctx.create_document(std::move(wrapping), "wrapping.overrides");
    for (const auto& [setting, expected] :
         {std::pair{value(false), "overrides/last"}, std::pair{value(0), "overrides/last"},
          std::pair{value(0.0), "overrides/aligned"}}) {
        overrides.set_variable("$wrap", setting);
        const auto& override_scene = overrides.layout({220, 110});
        input_router override_router;
        override_router.navigate(override_scene, focus_direction::next);
        CHECK(override_router.focused() == "overrides/last");
        override_router.navigate(override_scene, focus_direction::right);
        CHECK(override_router.focused() == expected);
    }

    value containers;
    CHECK(value::Parse(R"({
        "namespace":"containers",
        "key":{"type":"button","focus_enabled":true,"size":[20,20],
            "anchor_from":"top_left","anchor_to":"top_left"},
        "page":{"type":"screen","$outside_container|default":true,"controls":[
            {"group":{"type":"panel","size":[80,30],"anchor_from":"top_left","anchor_to":"top_left",
                "focus_container":"$registered","focus_navigation_mode_right":"stop","use_last_focus":true,
                "controls":[{"first@key":{}},{"second@key":{"offset":[40,0],"focus_change_right":"$link"}}]}},
            {"outside@key":{"offset":[100,0],"focus_identifier":"exit","focus_container":"$outside_container"}}
        ]}
    })",
                       containers, error));
    auto container_page = ctx.create_document(std::move(containers), "containers.page");
    for (const auto& [setting, registered] : {std::pair{value(false), false}, std::pair{value(1.0), false},
                                              std::pair{value(1), true}, std::pair{value(true), true}}) {
        container_page.set_variable("$registered", setting);
        const auto& container_scene = container_page.layout({160, 80});
        input_router container_router;
        container_router.press(container_scene, 1, 45, 5);
        CHECK(container_router.focused() == "page/group/second");
        container_router.navigate(container_scene, focus_direction::right);
        CHECK(container_router.focused() == (registered ? "page/group/second" : "page/outside"));
        container_router.press(container_scene, 1, 5, 5);
        container_router.press(container_scene, 1, 105, 5);
        container_router.navigate(container_scene, focus_direction::left);
        CHECK(container_router.focused() == (registered ? "page/group/first" : "page/group/second"));
    }
    container_page.set_variable("$registered", value(true));
    for (const auto& [link, expected] :
         {std::pair{"exit", "page/outside"}, std::pair{"outside", "page/group/second"}}) {
        container_page.set_variable("$link", value(link));
        const auto& container_scene = container_page.layout({160, 80});
        input_router container_router;
        container_router.press(container_scene, 1, 45, 5);
        container_router.navigate(container_scene, focus_direction::right);
        CHECK(container_router.focused() == expected);
    }
    container_page.set_variable("$outside_container", value(false));
    const auto& plain_origin = container_page.layout({160, 80});
    input_router no_container_router;
    no_container_router.press(plain_origin, 1, 5, 5);
    no_container_router.press(plain_origin, 1, 105, 5);
    no_container_router.navigate(plain_origin, focus_direction::left);
    CHECK(no_container_router.focused() == "page/group/second");

    value custom_routes;
    CHECK(value::Parse(R"({
        "namespace":"custom_routes",
        "panel":{"type":"panel","size":[60,70],"focus_container":true,
            "anchor_from":"top_left","anchor_to":"top_left"},
        "key":{"type":"button","size":[16,16],"focus_enabled":true,
            "anchor_from":"top_left","anchor_to":"top_left"},
        "page":{"type":"screen","$internal_visible|default":false,"$internal_x|default":50,
                "$nested|default":false,
                "$source_x|default":20,"$outside_visible|default":true,"controls":[
            {"source@panel":{"offset":["$source_x",0],"focus_navigation_mode_right":"custom",
                "focus_container_custom_right":"$routes","controls":[
                    {"inner_source@panel":{"focus_container":"$nested","size":[20,30],"controls":[
                        {"start@key":{"offset":[0,10],"focus_wrap_enabled":false}}
                    ]}},
                    {"internal@key":{"offset":["$internal_x",10],"visible":"$internal_visible"}}
                ]}},
            {"outside@key":{"offset":[65,10],"visible":"$outside_visible"}},
            {"destination@panel":{"offset":[100,0],"use_last_focus":true,"controls":[
                {"near@key":{"offset":[0,10],"focus_identifier":"landing"}},
                {"inner@panel":{"offset":[36,0],"controls":[{"landing@key":{"offset":[0,10]}}]}},
                {"landing@key":{"offset":[10,40]}}
            ]}}
        ]}
    })",
                       custom_routes, error));
    auto custom_page = ctx.create_document(std::move(custom_routes), "custom_routes.page");
    value entries;
    CHECK(value::Parse(R"([
        false,
        {"other_focus_container_name":"missing","focus_id_inside":"outside"},
        {"other_focus_container_name":"destination","focus_id_inside":"missing"},
        {"other_focus_container_name":"destination","focus_id_inside":"landing"},
        {"focus_id_inside":"outside"}
    ])",
                       entries, error));
    custom_page.set_variable("$routes", std::move(entries));
    input_router custom_router;
    const extent route_size{180, 90};
    custom_router.press(custom_page.layout(route_size), 1, 25, 15);
    custom_router.navigate(custom_page.layout(route_size), focus_direction::right);
    CHECK(custom_router.focused() == "page/destination/landing");
    custom_page.set_variable("$nested", value(true));
    custom_router.press(custom_page.layout(route_size), 1, 25, 15);
    custom_router.navigate(custom_page.layout(route_size), focus_direction::right);
    CHECK(custom_router.focused() == "page/outside");
    custom_page.set_variable("$nested", value(false));
    custom_page.set_variable("$internal_visible", value(true));
    custom_router.press(custom_page.layout(route_size), 1, 25, 15);
    custom_router.navigate(custom_page.layout(route_size), focus_direction::right);
    CHECK(custom_router.focused() == "page/destination/landing");
    custom_page.set_variable("$internal_x", value(25));
    custom_router.press(custom_page.layout(route_size), 1, 25, 15);
    custom_router.navigate(custom_page.layout(route_size), focus_direction::right);
    CHECK(custom_router.focused() == "page/source/internal");
    custom_page.set_variable("$internal_visible", value(false));

    CHECK(value::Parse(R"([{"other_focus_container_name":"destination"}])", entries, error));
    custom_page.set_variable("$routes", std::move(entries));
    custom_router.press(custom_page.layout(route_size), 1, 25, 15);
    custom_router.navigate(custom_page.layout(route_size), focus_direction::right);
    CHECK(custom_router.focused() == "page/destination/landing");
    input_router no_memory;
    no_memory.press(custom_page.layout(route_size), 1, 25, 15);
    no_memory.navigate(custom_page.layout(route_size), focus_direction::right);
    CHECK(no_memory.focused() == "page/destination/near");
    custom_page.set_variable("$source_x", value(155));
    custom_page.set_variable("$outside_visible", value(false));
    custom_router.press(custom_page.layout(route_size), 1, 160, 15);
    CHECK(custom_router.focused() == "page/source/inner_source/start");
    custom_router.navigate(custom_page.layout(route_size), focus_direction::right);
    CHECK(custom_router.focused() == "page/source/inner_source/start");
    custom_page.set_variable("$source_x", value(20));
    custom_page.set_variable("$outside_visible", value(true));

    CHECK(value::Parse(R"([{"other_focus_container_name":"missing"}])", entries, error));
    custom_page.set_variable("$routes", std::move(entries));
    custom_router.press(custom_page.layout(route_size), 1, 25, 15);
    custom_router.navigate(custom_page.layout(route_size), focus_direction::right);
    CHECK(custom_router.focused() == "page/outside");

    value transitions;
    CHECK(value::Parse(R"({
        "namespace":"transitions",
        "panel":{"type":"panel","size":[120,30],"focus_container":true,
            "anchor_from":"top_left","anchor_to":"top_left"},
        "key":{"type":"button","size":[16,16],"focus_enabled":true,
            "anchor_from":"top_left","anchor_to":"top_left"},
        "page":{"type":"screen","controls":[
            {"group@panel":{"offset":[20,0],"focus_navigation_mode_right":"$mode",
                "focus_wrap_enabled":"$wrap","controls":[
                    {"start@key":{}},
                    {"inner@panel":{"offset":[60,0],"visible":"$child",
                        "focus_navigation_mode_right":"contained","controls":[{"child@key":{}}]}},
                    {"far@key":{"offset":[90,0]}}
                ]}},
            {"outside@panel":{"offset":[50,0],"visible":"$peer","controls":[{"peer@key":{}}]}},
            {"plain@key":{"offset":[55,0],"visible":"$plain"}}
        ]}
    })",
                       transitions, error));
    auto travel = ctx.create_document(std::move(transitions), "transitions.page");

    struct transition_case {
        const char* mode;
        bool peer, child, plain, wrap;
        float start;
        const char* expected;
    };

    const transition_case cases[] = {
        {"stop", true, true, false, true, 25, "page/group/start"},
        {"stop", false, true, false, true, 25, "page/group/start"},
        {"stop", false, false, false, true, 25, "page/group/far"},
        {"stop", false, false, true, true, 25, "page/group/start"},
        {"stop", false, false, false, true, 115, "page/group/start"},
        {"stop", false, false, false, false, 115, "page/group/far"},
        {"contained", true, true, false, true, 25, "page/group/start"},
        {"contained", false, true, false, true, 25, "page/group/inner/child"},
        {"contained", false, true, false, true, 85, "page/group/inner/child"},
        {"contained", false, false, true, true, 25, "page/plain"},
    };
    for (const auto& test : cases) {
        travel.set_variable("$mode", value(test.mode));
        travel.set_variable("$peer", value(test.peer));
        travel.set_variable("$child", value(test.child));
        travel.set_variable("$plain", value(test.plain));
        travel.set_variable("$wrap", value(test.wrap));
        const auto& travel_scene = travel.layout({180, 90});
        input_router traveler;
        traveler.press(travel_scene, 1, test.start, 5);
        traveler.navigate(travel_scene, focus_direction::right);
        CHECK(traveler.focused() == test.expected);
    }

    value scroll_routes;
    CHECK(value::Parse(R"({
        "namespace":"scroll_routes",
        "key":{"type":"button","size":[20,20],"focus_enabled":true,
            "anchor_from":"top_left","anchor_to":"top_left"},
        "page":{"type":"screen","$padding|default":null,"vertical_scroll_delta":"$padding","controls":[
            {"scroll":{"type":"scroll_view","size":[60,60],"offset":[10,10],
                "anchor_from":"top_left","anchor_to":"top_left","scroll_view_port":"window","scroll_content":"list",
                "controls":[{"window":{"type":"panel","size":[60,60],"anchor_from":"top_left","anchor_to":"top_left",
                    "controls":[{"list":{"type":"panel","size":[60,220],"anchor_from":"top_left","anchor_to":"top_left",
                        "controls":[
                            {"first@key":{"offset":[5,10],"default_focus_precedence":1}},
                            {"disabled@key":{"offset":[5,36],"enabled":false}},
                            {"second@key":{"offset":[5,85]}},
                            {"third@key":{"offset":[5,145]}}
                        ]}}]}}]}},
            {"outside@key":{"offset":[15,46]}}
        ]}
    })",
                       scroll_routes, error));
    const extent scroll_size{180, 110};
    for (const auto& [padding, second_offset, third_offset, back_offset, first_offset] :
         {std::tuple{value(), 65.f, 125.f, 65.f, 0.f}, std::tuple{value(8), 53.f, 113.f, 77.f, 2.f},
          std::tuple{value(true), 46.f, 106.f, 84.f, 9.f}}) {
        auto scroll_page = ctx.create_document(scroll_routes, "scroll_routes.page");
        scroll_page.set_variable("$padding", padding);
        input_router scroll_router;
        const auto move_focus = [&](focus_direction direction) {
            scroll_page.apply_input(scroll_router.navigate(scroll_page.layout(scroll_size), direction));
        };
        const auto offset = [&] {
            const auto& frame = scroll_page.layout(scroll_size);
            return frame.controls[1].scroll_offset;
        };
        move_focus(focus_direction::next);
        CHECK(scroll_router.focused() == "page/scroll/window/list/first" && offset() == 0.f);
        move_focus(focus_direction::down);
        CHECK(scroll_router.focused() == "page/scroll/window/list/second" && offset() == second_offset);
        CHECK(scroll_router.reconcile(scroll_page.layout(scroll_size)).empty());
        move_focus(focus_direction::down);
        CHECK(scroll_router.focused() == "page/scroll/window/list/third" && offset() == third_offset);
        move_focus(focus_direction::up);
        CHECK(scroll_router.focused() == "page/scroll/window/list/second");
        CHECK(offset() == back_offset);
        move_focus(focus_direction::up);
        CHECK(scroll_router.focused() == "page/scroll/window/list/first");
        CHECK(offset() == first_offset);
    }

    std::cout << "Default focus, authored navigation, container boundaries, wrapping, modal input and "
                 "capture cancellation passed\n";
}
