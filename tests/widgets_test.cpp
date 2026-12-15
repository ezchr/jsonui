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

bool checked(const control& node) {
    const auto* result = node.property_bag.Find("#toggle_state");
    return result && result->BoolOr(false);
}

}

int main() {
    const auto dir =
        fs::temp_directory_path() /
        ("jsonui-widgets-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    struct cleanup {
        fs::path path;

        ~cleanup() {
            std::error_code error;
            fs::remove_all(path, error);
        }
    } guard{dir};

    fs::create_directories(dir);
    std::ofstream(dir / "widgets.json") << R"JSON({
      "namespace": "widgets",
      "custom_slider": {
        "type": "slider",
        "focus_enabled": true,
        "size": [100, 16],
        "anchor_from": "top_left", "anchor_to": "top_left",
        "slider_steps": 5,
        "slider_box_control": "custom_handle",
        "background_control": "rail",
        "background_hover_control": "rail_hover",
        "progress_control": "fill",
        "progress_hover_control": "hover_fill",
        "slider_track_button": "button.volume",
        "slider_small_increase_button": "button.volume_up",
        "slider_small_decrease_button": "button.volume_down",
        "property_bag": {"#slider_value": 0},
        "controls": [
          {"rail": {"type":"image","texture":"rail","size":["100%",8]}},
          {"rail_hover": {"type":"image","visible":false,"texture":"rail_hover","size":["100%",8]}},
          {"bar_art":{"type":"panel","size":["100%",8],"controls":[
            {"fill":{"type":"image","texture":"fill","size":["100%",8],"clip_direction":"left",
              "clip_pixelperfect":false}},
            {"hover_fill":{"type":"image","texture":"hover_fill","size":["100%",8],"clip_direction":"right",
              "clip_pixelperfect":false}},
            {"slider_progress":{"type":"image","texture":"unused","clip_direction":"left","clip_ratio":0.5}}
          ]}},
          {"custom_handle": {"type":"slider_box","size":[10,16],"layer":2,
             "default_control":"rest", "hover_control":"lit", "locked_control":"locked",
             "controls":[
                {"rest":{"type":"image","texture":"rest","size":[10,16]}},
                {"lit":{"type":"image","visible":false,"texture":"lit","size":[10,16]}},
                {"locked":{"type":"image","visible":false,"texture":"locked","size":[10,16]}}
             ]}}
        ]
      },
      "main": {
        "type":"screen",
        "controls":[
          {"panel":{"type":"panel","size":[150,120],"anchor_from":"top_left","anchor_to":"top_left","offset":[20,10],"controls":[
            {"volume@widgets.custom_slider":{"offset":[5,5],"bindings":[{"binding_name":"#volume","binding_name_override":"#slider_value","binding_condition":"visible"}]}},
            {"readout":{"type":"label","text":"#number","size":[30,10],"anchor_from":"top_left","anchor_to":"top_left","offset":[0,24],
              "bindings":[{"binding_type":"view","source_control_name":"volume","source_property_name":"#slider_value","target_property_name":"#number"}]}},
            {"vertical":{"type":"slider","size":[14,80],"anchor_from":"top_left","anchor_to":"top_left","offset":[115,0],
              "slider_direction":"vertical","slider_steps":1,"slider_box_control":"knob","property_bag":{"#slider_value":0.25},"controls":[
              {"knob":{"type":"slider_box","size":[14,10]}}]}},
            {"edit":{"type":"edit_box","focus_enabled":true,"size":[80,12],"anchor_from":"top_left","anchor_to":"top_left","offset":[0,42],"max_length":4,
              "text_control":"display_text","property_bag":{"#property_field":"A"},"controls":[{"display_text":{"type":"label","text":"initial","size":[80,12]}}]}},
            {"switch":{"type":"toggle","size":[20,14],"anchor_from":"top_left","anchor_to":"top_left","offset":[0,60],
              "toggle_default_state":false,"checked_control":"on","unchecked_control":"off","controls":[{"on":{"type":"image","visible":false}},{"off":{"type":"image"}}]}},
            {"disabled@widgets.custom_slider":{"offset":[0,88],"enabled":false}}
          ]}}
        ]
      },
      "collections":{"type":"screen","controls":[{"list":{"type":"grid","size":[100,40],"grid_dimensions":[1,2],"collection_name":"rows","grid_item_template":"widgets.row"}}]},
      "row@widgets.custom_slider":{"bindings":[{"binding_type":"collection","binding_collection_name":"rows","binding_name":"#amount","binding_name_override":"#slider_value"}]},
      "scroll":{"type":"screen","controls":[{"scroller":{"type":"scroll_view","size":[100,100],"anchor_from":"top_left","anchor_to":"top_left","offset":[5,5],
          "scroll_view_port":"vp","scroll_content":"rows","scrollbar_track":"rail","scrollbar_box":"thumb","controls":[
          {"vp":{"type":"panel","size":[80,100],"anchor_from":"top_left","anchor_to":"top_left","controls":[{"rows":{"type":"panel","size":[80,250],"anchor_from":"top_left","anchor_to":"top_left","controls":[{"item":{"type":"button","size":[20,20],"anchor_from":"top_left","anchor_to":"top_left","offset":[0,160]}}]}}]}},
          {"rail":{"type":"scroll_track","size":[10,100],"anchor_from":"top_left","anchor_to":"top_left","offset":[90,0]}},
          {"thumb":{"type":"scrollbar_box","draggable":"vertical","size":[10,100],"anchor_from":"top_left","anchor_to":"top_left","offset":[90,0]}}
        ]}}]},
      "horizontal_scroll":{"type":"screen","controls":[{"scroller":{"type":"scroll_view","size":[100,100],
          "anchor_from":"top_left","anchor_to":"top_left","offset":[5,5],
          "gesture_control_enabled":true,"scrollbar_touch_button":"button.pan_columns","button_mappings":[
            {"from_button_id":"button.menu_select","to_button_id":"button.pan_columns","mapping_type":"pressed"}],
          "scroll_view_port":"window","scroll_content":"columns","scrollbar_track":"rail","scrollbar_box":"thumb",
          "controls":[
          {"window":{"type":"panel","size":[80,70],"anchor_from":"top_left","anchor_to":"top_left","controls":[
            {"columns":{"type":"panel","draggable":"horizontal","size":[1000,70],"anchor_from":"top_left",
              "anchor_to":"top_left","controls":[
              {"first":{"type":"button","focus_enabled":true,"default_focus_precedence":1,
                "size":[20,20],"anchor_from":"top_left","anchor_to":"top_left"}},
              {"tile":{"type":"button","focus_enabled":true,"size":[20,20],
                "anchor_from":"top_left","anchor_to":"top_left","offset":[105,0]}},
              {"below":{"type":"button","focus_enabled":true,"size":[20,15],
                "anchor_from":"top_left","anchor_to":"top_left","offset":[0,110]}}
            ]}}
          ]}},
          {"rail":{"type":"scroll_track","size":[85,10],"anchor_from":"top_left","anchor_to":"top_left","offset":[0,85]}},
          {"thumb":{"type":"scrollbar_box","draggable":"horizontal","size":[85,10],
              "anchor_from":"top_left","anchor_to":"top_left","offset":[0,85]}}
        ]}}]},
      "resizing_scroll":{"type":"screen","$auto_jump|default":true,"$thumb_visible|default":true,
        "$elastic_fit|default":true,"$scroll_hover|default":true,"controls":[
        {"observer":{"type":"panel","bindings":[{"binding_type":"view","source_control_name":"history",
          "source_property_name":"#scrolled_to_end","target_property_name":"#at_end"}]}},
        {"history":{"type":"scroll_view","size":[90,100],"anchor_from":"top_left","anchor_to":"top_left",
          "jump_to_bottom_on_update":"$auto_jump","hover_enabled":"$scroll_hover",
          "scroll_view_port":"window","scroll_content":"body",
          "scrollbar_track":"rail","scrollbar_box":"thumb","allow_scroll_even_when_content_fits":"$elastic_fit",
          "scrollbar_touch_button":"button.pan_list","button_mappings":[{"from_button_id":"button.menu_select",
            "to_button_id":"button.pan_list","mapping_type":"pressed"}],"bindings":[
            {"binding_name":"#gesture_control_enabled"},
            {"binding_name":"#jump","binding_name_override":"#force_scroll_to_end","binding_condition":"always_when_visible"}
          ],"controls":[
            {"window":{"type":"panel","size":[80,100],"anchor_from":"top_left","anchor_to":"top_left","controls":[
              {"body":{"type":"panel","size":[80,100],"anchor_from":"top_left","anchor_to":"top_left","bindings":[
                {"binding_name":"#body_size","binding_name_override":"#size"}
              ],"controls":[{"tile":{"type":"button","size":[60,50],"offset":[0,20],
                "anchor_from":"top_left","anchor_to":"top_left"}}]}}
            ]}},
            {"rail":{"type":"scroll_track","size":[10,100],"anchor_from":"top_right","anchor_to":"top_right"}},
            {"decoy":{"type":"scrollbar_box","draggable":"horizontal","size":[1,1]}},
            {"thumb":{"type":"scrollbar_box","draggable":"vertical","visible":"$thumb_visible","size":[10,100],
              "anchor_from":"top_right","anchor_to":"top_right"}}
          ]
        }}
      ]},
      "scrollbar_visibility":{"type":"screen","$show_bar|default":false,"$touch_bar|default":false,
        "$gesture_scroll|default":false,"$thumb_initial|default":true,"controls":[
        {"observer":{"type":"panel","bindings":[
          {"binding_type":"view","source_control_name":"history",
           "source_property_name":"#scroll_bar_visible","target_property_name":"#bar"},
          {"binding_type":"view","source_control_name":"history",
           "source_property_name":"#scrollbar_hit_bottom","target_property_name":"#bottom"}
        ]}},
        {"history":{"type":"scroll_view","size":[100,100],"anchor_from":"top_left","anchor_to":"top_left",
          "scrollbar_always_visible":"$show_bar","scroll_box_and_track_panel":"bar",
          "touch_mode":"$touch_bar","gesture_control_enabled":"$gesture_scroll",
          "scrollbar_touch_button":"button.touch_bar","button_mappings":[{"from_button_id":"button.menu_select",
            "to_button_id":"button.touch_bar","mapping_type":"pressed"}],
          "scroll_view_port":"window","scroll_content":"body","scrollbar_track":"rail","scrollbar_box":"thumb",
          "controls":[{"columns":{"type":"stack_panel","orientation":"horizontal","size":[100,100],
            "controls":[
              {"window":{"type":"panel","size":["fill",100],"controls":[
                {"body":{"type":"panel","size":["100%","180px - 100%x"],
                  "bindings":[{"binding_name":"#body_size","binding_name_override":"#size"}]}}
              ]}},
              {"bar":{"type":"panel","size":[30,100],"controls":[
                {"rail":{"type":"scroll_track","size":[30,100],"alpha":0.7}},
                {"thumb":{"type":"scrollbar_box","draggable":"vertical","size":[30,100],
                  "visible":"$thumb_initial","controls":[
                    {"art":{"type":"panel","alpha":0.35,"propagate_alpha":true,"controls":[
                      {"ink":{"type":"image","texture":"textures/ui/sample","alpha":0.5}}
                    ]}},
                    {"detail":{"type":"panel","alpha":0.4}}
                  ]
                }}
              ]}}
            ]
          }}]
        }}
      ]},
      "wheel_peer":{"type":"scroll_view","size":[80,55],"anchor_from":"top_left","anchor_to":"top_left",
          "$window_width|default":68,"$global_input|default":false,"$scroll_anywhere|default":false,
          "$row_modal|default":false,
          "always_handle_scrolling":"$scroll_anywhere",
          "scroll_speed":23,"scroll_view_port":"window","scroll_content":"body","scrollbar_track":"rail",
          "scrollbar_box":"thumb","controls":[
        {"window":{"type":"panel","size":["$window_width",50],"anchor_from":"top_left","anchor_to":"top_left","controls":[
          {"body":{"type":"panel","size":["100%",220],"anchor_from":"top_left","anchor_to":"top_left",
            "controls":[{"row":{"type":"button","size":[12,12],"anchor_from":"top_left","anchor_to":"top_left",
              "offset":[10,10],"focus_enabled":true,"modal":"$row_modal",
              "always_listen_to_input":"$global_input"}}]}}
        ]}},
        {"rail":{"type":"scroll_track","size":[10,50],"anchor_from":"top_right","anchor_to":"top_right"}},
        {"thumb":{"type":"scrollbar_box","draggable":"vertical","size":[10,50],
          "anchor_from":"top_right","anchor_to":"top_right"}}
      ]},
      "wheel_routing":{"type":"screen","$outer_height|default":230,"$route_anywhere|default":false,
          "$track_active|default":true,"$inner_width|default":68,"$inner_global|default":false,
          "$inner_anywhere|default":false,"$inner_row_modal|default":false,"controls":[
        {"outer":{"type":"scroll_view","size":[104,90],"anchor_from":"top_left","anchor_to":"top_left",
          "offset":[5,5],"scroll_speed":7,"always_handle_scrolling":"$route_anywhere",
          "scroll_view_port":"window","scroll_content":"body","scrollbar_track":"rail","scrollbar_box":"thumb",
          "controls":[
            {"window":{"type":"panel","size":[60,80],"anchor_from":"top_left","anchor_to":"top_left",
              "offset":[8,4],"controls":[
                {"body":{"type":"panel","size":[60,"$outer_height"],"anchor_from":"top_left",
                  "anchor_to":"top_left","controls":[{"inner@wheel_peer":{"layer":20,
                    "$window_width":"$inner_width","$global_input":"$inner_global",
                    "$scroll_anywhere":"$inner_anywhere","$row_modal":"$inner_row_modal"}},
                    {"inner_at_end@wheel_peer":{"layer":20,"offset":[0,150]}}]}}
            ]}},
            {"rail":{"type":"scroll_track","size":[10,80],"anchor_from":"top_left","anchor_to":"top_left",
              "offset":[110,4],"enabled":"$track_active"}},
            {"thumb":{"type":"scrollbar_box","draggable":"vertical","size":[10,80],
              "anchor_from":"top_left","anchor_to":"top_left","offset":[110,4]}}
          ]
        }},
        {"peer@wheel_peer":{"offset":[140,5]}}
      ]},
      "wheel_modals":{"type":"screen","$first_modal|default":true,"$inline|default":false,
          "$background_anywhere|default":false,"$second_layer|default":3,"$decoration|default":false,
          "controls":[
        {"background@wheel_peer":{"offset":[5,5],"$scroll_anywhere":"$background_anywhere"}},
        {"first":{"type":"input_panel","size":[88,120],"anchor_from":"top_left","anchor_to":"top_left",
          "offset":[95,5],"modal":"$first_modal","inline_modal":"$inline","layer":3,
          "bindings":[{"binding_name":"#first_modal","binding_name_override":"#modal"}],"controls":[
            {"first_list@wheel_peer":{}},
            {"child":{"type":"input_panel","size":[80,55],"anchor_from":"top_left","anchor_to":"top_left",
              "offset":[0,60],"modal":true,"layer":-2,"controls":[{"child_list@wheel_peer":{}}]}}
          ]}},
        {"second":{"type":"input_panel","size":[80,55],"anchor_from":"top_left","anchor_to":"top_left",
          "offset":[185,5],"modal":true,"layer":"$second_layer","controls":[{"second_list@wheel_peer":{}}]}},
        {"decoration":{"type":"panel","modal":true,"layer":8,"visible":"$decoration"}}
      ]},
      "touch_empty_rows":{"type":"panel"},
      "touch_nested_rows":{"type":"panel","controls":[
        {"inner@touch_list":{"offset":[6,5],"visible":"$show_nested","$rows":"widgets.touch_empty_rows"}}
      ]},
      "touch_list":{"type":"scroll_view","anchor_from":"top_left","anchor_to":"top_left",
          "$list_size|default":[80,55],"$rows|default":"widgets.touch_empty_rows","size":"$list_size",
          "always_listen_to_input":true,"always_handle_pointer":true,"gesture_control_enabled":true,
          "scrollbar_touch_button":"button.touch_list","button_mappings":[{"from_button_id":"button.menu_select",
            "to_button_id":"button.touch_list","mapping_type":"pressed","button_up_right_of_first_refusal":true}],
          "scroll_view_port":"window","scroll_content":"body","scrollbar_track":"rail","scrollbar_box":"thumb",
          "controls":[
        {"window":{"type":"panel","size":["100% - 8px","100%"],"clips_children":true,
          "anchor_from":"top_left","anchor_to":"top_left","controls":[
            {"body":{"type":"panel","size":["100%",220],"anchor_from":"top_left","anchor_to":"top_left",
              "controls":[{"rows@$rows":{}}]}}
          ]}},
        {"rail":{"type":"scroll_track","size":[8,"100%"],"anchor_from":"top_right","anchor_to":"top_right"}},
        {"thumb":{"type":"scrollbar_box","size":[8,"100%"],"draggable":"vertical",
          "anchor_from":"top_right","anchor_to":"top_right"}}
      ]},
      "touch_nested":{"type":"screen","$show_nested|default":true,"controls":[
        {"outer@touch_list":{"offset":[8,8],"$list_size":[105,85],"$rows":"widgets.touch_nested_rows"}},
        {"overlay":{"type":"button","anchor_from":"top_left","anchor_to":"top_left","offset":[25,20],
          "size":[20,20],"layer":40}}
      ]}
    })JSON";
    context ctx;
    CHECK(ctx.load_ui_directories({dir}));
    auto ui = ctx.create("widgets.main");
    ui.set("#volume", 1);
    input_router router;
    const extent viewport{200, 150};
    const auto& initial = ui.layout(viewport);
    const auto& volume = get(initial, "volume");
    CHECK(close(volume.bounds.x, 25) && close(volume.bounds.y, 15));
    CHECK(close(volume.slider_start, 30) && close(volume.slider_end, 120));
    CHECK(close(volume.slider_thumb.x, 47.5));
    CHECK(numeric(volume, "#slider_value") == 1);
    CHECK(get(initial, "readout").text == "1");
    const texture_asset fillTexture{.width = 16, .height = 8};
    const auto fill = sprite_geometry(get(initial, "fill"), fillTexture);
    const auto hoverFill = sprite_geometry(get(initial, "hover_fill"), fillTexture);
    CHECK(fill.size() == 1 && close(fill[0].destination.width, 25) && close(fill[0].source.width, 4));
    CHECK(hoverFill.size() == 1 && close(hoverFill[0].destination.width, 25) &&
          close(hoverFill[0].destination.x, get(initial, "hover_fill").bounds.x + 75));
    CHECK(!get(initial, "slider_progress").slider_progress_ratio);
    CHECK(find(initial, "rail_hover") == nullptr);
    ui.apply_input(router.move(initial, 1, 80, 20));
    const auto& hovered = ui.layout(viewport);
    CHECK(find(hovered, "rail_hover") && find(hovered, "lit"));
    auto press = router.press(hovered, 1, 97.5f, 20);
    CHECK(press.back().phase == input_phase::change && press.back().data.NumberOr(-1) == 3);
    CHECK(press.back().action == "button.volume");
    ui.apply_input(press);
    const auto& moved = ui.layout(viewport);
    CHECK(numeric(get(moved, "volume"), "#slider_value") == 3);
    CHECK(get(moved, "readout").text == "3");
    CHECK(close(get(moved, "volume").slider_thumb.x, 92.5));
    ui.apply_input(router.move(moved, 1, 400, 20));
    CHECK(numeric(get(ui.layout(viewport), "volume"), "#slider_value") == 4);
    ui.apply_input(router.release(ui.layout(viewport), 1, 400, 20));
    ui.apply_input(router.navigate(ui.layout(viewport), focus_direction::left));
    CHECK(numeric(get(ui.layout(viewport), "volume"), "#slider_value") == 3);
    ui.set("#volume", 2);
    CHECK(numeric(get(ui.layout(viewport), "volume"), "#slider_value") == 2);
    CHECK(get(ui.layout(viewport), "readout").text == "2");
    const auto& vertical = get(ui.layout(viewport), "vertical");
    CHECK(vertical.slider_vertical && close(vertical.slider_thumb.y, 27.5));
    ui.apply_input(router.press(ui.layout(viewport), 2, 140, 45));
    ui.apply_input(router.move(ui.layout(viewport), 2, 140, -100));
    CHECK(close(numeric(get(ui.layout(viewport), "vertical"), "#slider_value"), 0));
    ui.apply_input(router.release(ui.layout(viewport), 2, 140, 400));
    CHECK(close(numeric(get(ui.layout(viewport), "vertical"), "#slider_value"), 1));
    ui.apply_input(router.press(ui.layout(viewport), 3, 30, 55));
    ui.apply_input(router.release(ui.layout(viewport), 3, 30, 55));
    ui.apply_input(router.text(ui.layout(viewport), "\xC3\xA9"
                                                    "BCD"));
    CHECK(get(ui.layout(viewport), "display_text").text == "A");
    ui.apply_input(router.text(ui.layout(viewport), "\xC3\xA9"
                                                    "BC"));
    CHECK(get(ui.layout(viewport), "display_text").text == "A\xC3\xA9"
                                                           "BC");
    ui.apply_input(router.backspace(ui.layout(viewport)));
    CHECK(get(ui.layout(viewport), "display_text").text == "A\xC3\xA9"
                                                           "B");
    ui.apply_input(router.press(ui.layout(viewport), 4, 30, 75));
    ui.apply_input(router.release(ui.layout(viewport), 4, 30, 75));
    CHECK(checked(get(ui.layout(viewport), "switch")) && find(ui.layout(viewport), "on"));
    CHECK(!find(ui.layout(viewport), "off"));
    CHECK(router.press(ui.layout(viewport), 5, 30, 105).empty());
    CHECK(numeric(get(ui.layout(viewport), "disabled"), "#slider_value") == 0);

    auto collection = ctx.create("widgets.collections");
    collection.set_collection("rows", {{{"#amount", value(1)}}, {{"#amount", value(3)}}});
    const auto& rows = collection.layout({100, 40});
    std::vector<const control*> sliders;
    for (const auto& node : rows.controls) {
        if (node.type == "slider")
            sliders.push_back(&node);
    }
    CHECK(sliders.size() == 2 && sliders[0]->index == 0 && sliders[1]->index == 1);
    CHECK(numeric(*sliders[0], "#slider_value") == 1 && numeric(*sliders[1], "#slider_value") == 3);
    const auto first_path = sliders[0]->path;
    const auto second_path = sliders[1]->path;
    const auto x = sliders[0]->slider_end - 0.1f;
    const auto y = sliders[0]->bounds.y + sliders[0]->bounds.height * .5f;
    input_router row_router;
    collection.apply_input(row_router.press(rows, 1, x, y));
    const auto& updated = collection.layout({100, 40});
    for (const auto& node : updated.controls) {
        if (node.path == first_path)
            CHECK(numeric(node, "#slider_value") == 4);
        if (node.path == second_path)
            CHECK(numeric(node, "#slider_value") == 3);
    }
    collection.set_collection("rows", {{{"#amount", value(0)}}, {{"#amount", value(2)}}});
    const auto& reset = collection.layout({100, 40});
    for (const auto& node : reset.controls) {
        if (node.path == first_path)
            CHECK(numeric(node, "#slider_value") == 0);
        if (node.path == second_path)
            CHECK(numeric(node, "#slider_value") == 2);
    }

    auto scroll = ctx.create("widgets.scroll");
    input_router scroll_router;
    const auto& before = scroll.layout({120, 120});
    CHECK(close(get(before, "scroller").scroll_range, 150));
    CHECK(close(get(before, "thumb").bounds.height, 40));
    CHECK(before.hit_test(10, 100)->id == "scroller");
    scroll.apply_input(scroll_router.scroll(before, 10, 10, 75));
    const auto& after = scroll.layout({120, 120});
    CHECK(close(get(after, "thumb").bounds.y, 35));
    CHECK(close(get(after, "rows").bounds.y, -70));
    CHECK(after.hit_test(10, 95)->id == "item");
    scroll.apply_input(scroll_router.press(after, 1, 100, 45));
    scroll.apply_input(scroll_router.move(scroll.layout({120, 120}), 1, 100, 200));
    CHECK(close(get(scroll.layout({120, 120}), "scroller").scroll_offset, 150));
    CHECK(close(get(scroll.layout({120, 120}), "thumb").bounds.y, 65));
    scroll.apply_input(scroll_router.release(scroll.layout({120, 120}), 1, 100, 200));
    scroll.apply_input(scroll_router.press(scroll.layout({120, 120}), 2, 100, 5));
    CHECK(close(get(scroll.layout({120, 120}), "scroller").scroll_offset, 0));

    auto horizontal = ctx.create("widgets.horizontal_scroll");
    input_router horizontal_router;
    const auto& left = horizontal.layout({120, 120});
    CHECK(get(left, "scroller").scroll_horizontal);
    CHECK(close(get(left, "scroller").scroll_range, 920));
    CHECK(close(get(left, "thumb").bounds.width, 9));
    CHECK(close(get(left, "thumb").bounds.height, 10));
    CHECK(horizontal_router.scroll(left, 15, 10, 70).empty());
    CHECK(!left.hit_test(45, 10) || left.hit_test(45, 10)->id != "tile");
    input_router keyboard;
    keyboard.navigate(left, focus_direction::next);
    CHECK(keyboard.focused().ends_with("/first"));
    const auto verticalNavigation = keyboard.navigate(left, focus_direction::down);
    CHECK(keyboard.focused().ends_with("/below"));
    CHECK(std::ranges::none_of(verticalNavigation, [](const auto& event) {
        return event.property == "#scroll_offset";
    }));
    horizontal.apply_input(horizontal_router.scroll(left, 15, 10, 70, 5));
    const auto& shifted = horizontal.layout({120, 120});
    CHECK(close(get(shifted, "scroller").scroll_offset, 70));
    CHECK(close(get(shifted, "columns").bounds.x, -65));
    CHECK(close(get(shifted, "columns").bounds.y, 5));
    CHECK(shifted.hit_test(45, 10)->id == "tile");
    const float grab = get(shifted, "thumb").bounds.x + 3;
    horizontal.apply_input(horizontal_router.press(shifted, 3, grab, 95));
    CHECK(horizontal_router.move(horizontal.layout({120, 120}), 3, grab, 110).empty());
    horizontal.apply_input(horizontal_router.move(horizontal.layout({120, 120}), 3, grab + 17, 110));
    CHECK(close(get(horizontal.layout({120, 120}), "scroller").scroll_offset, 270));
    horizontal.apply_input(horizontal_router.move(horizontal.layout({120, 120}), 3, 110, 110));
    const auto& right = horizontal.layout({120, 120});
    CHECK(close(get(right, "scroller").scroll_offset, 920));
    CHECK(close(get(right, "thumb").bounds.x, 81));
    horizontal.apply_input(horizontal_router.release(right, 3, 110, 110));
    horizontal.apply_input(horizontal_router.press(horizontal.layout({120, 120}), 4, 22, 95));
    CHECK(close(get(horizontal.layout({120, 120}), "scroller").scroll_offset, 160));
    horizontal.apply_input(horizontal_router.release(horizontal.layout({120, 120}), 4, 22, 95));
    horizontal.apply_input(horizontal_router.press(horizontal.layout({120, 120}), 4, 5, 95));
    CHECK(close(get(horizontal.layout({120, 120}), "scroller").scroll_offset, 0));
    horizontal.apply_input(horizontal_router.release(horizontal.layout({120, 120}), 4, 5, 95));
    horizontal.apply_input(horizontal_router.scroll(horizontal.layout({120, 120}), 15, 10, .1f, 0.f));
    const auto& substep = horizontal.layout({120, 120});
    CHECK(close(get(substep, "scroller").scroll_offset, .1));
    CHECK(close(get(substep, "columns").bounds.x, 5));
    horizontal.apply_input(horizontal_router.scroll(substep, 15, 10, .1f, 0.f));
    const auto& stepped = horizontal.layout({120, 120});
    CHECK(close(get(stepped, "scroller").scroll_offset, .2));
    CHECK(close(get(stepped, "columns").bounds.x, 4.875));
    CHECK(close(get(stepped, "thumb").bounds.x, 5 + .125 * 76 / 920));

    auto history = ctx.create("widgets.resizing_scroll");
    const extent historyViewport{120, 120};
    input_router historyRouter;
    const auto atEnd = [](const frame& scene) {
        const auto* flag = get(scene, "observer").property_bag.Find("#at_end");
        return flag && flag->BoolOr(false);
    };
    const auto offset = [](const frame& scene) {
        return get(scene, "history").scroll_offset;
    };
    const auto resizeBody = [](screen& page, int height) {
        auto size = value::MakeArray();
        size.array = {value(80), value(height)};
        page.set("#body_size", std::move(size));
    };
    resizeBody(history, 180);
    CHECK(offset(history.layout(historyViewport)) == 80 && atEnd(history.layout(historyViewport)));
    history.apply_input(historyRouter.scroll(history.layout(historyViewport), 10, 10, -25));
    CHECK(offset(history.layout(historyViewport)) == 55 && !atEnd(history.layout(historyViewport)));
    CHECK(offset(history.layout({126, 120})) == 55);
    resizeBody(history, 240);
    CHECK(offset(history.layout(historyViewport)) == 140 && atEnd(history.layout(historyViewport)));
    resizeBody(history, 70);
    CHECK(offset(history.layout(historyViewport)) == 0 && atEnd(history.layout(historyViewport)));

    auto manualHistory = ctx.create("widgets.resizing_scroll", {{"$auto_jump", value(1.0)}});
    resizeBody(manualHistory, 240);
    CHECK(offset(manualHistory.layout(historyViewport)) == 0 && atEnd(manualHistory.layout(historyViewport)));
    manualHistory.apply_input(historyRouter.scroll(manualHistory.layout(historyViewport), 10, 10, 120));
    resizeBody(manualHistory, 140);
    CHECK(offset(manualHistory.layout(historyViewport)) == 40 &&
          atEnd(manualHistory.layout(historyViewport)));
    resizeBody(manualHistory, 240);
    CHECK(offset(manualHistory.layout(historyViewport)) == 40 &&
          atEnd(manualHistory.layout(historyViewport)));
    manualHistory.apply_input(historyRouter.scroll(manualHistory.layout(historyViewport), 10, 10, .1f));
    CHECK(close(offset(manualHistory.layout(historyViewport)), 40.1) &&
          atEnd(manualHistory.layout(historyViewport)));
    manualHistory.apply_input(historyRouter.scroll(manualHistory.layout(historyViewport), 10, 10, .9f));
    CHECK(close(offset(manualHistory.layout(historyViewport)), 41) &&
          !atEnd(manualHistory.layout(historyViewport)));
    manualHistory.set("#jump", value(1));
    CHECK(close(offset(manualHistory.layout(historyViewport)), 41));
    manualHistory.set("#jump", value(true));
    CHECK(offset(manualHistory.layout(historyViewport)) == 140 &&
          atEnd(manualHistory.layout(historyViewport)));
    const auto& forced = get(manualHistory.layout(historyViewport), "history");
    const auto* consumed = forced.property_bag.Find("#force_scroll_to_end");
    CHECK(consumed && !consumed->BoolOr(true));
    const std::string historyPath = forced.path;
    manualHistory.apply_input(historyRouter.scroll(manualHistory.layout(historyViewport), 10, 10, -30));
    CHECK(offset(manualHistory.layout(historyViewport)) == 110 &&
          !atEnd(manualHistory.layout(historyViewport)));
    manualHistory.set("#jump", value(false));
    CHECK(offset(manualHistory.layout(historyViewport)) == 110);
    manualHistory.set("#jump", value(true));
    CHECK(offset(manualHistory.layout(historyViewport)) == 140);
    manualHistory.apply_input(historyRouter.scroll(manualHistory.layout(historyViewport), 10, 10, -30));
    CHECK(offset(manualHistory.layout(historyViewport)) == 110);
    manualHistory.set_control_property(historyPath, "#force_scroll_to_end", value(true));
    CHECK(offset(manualHistory.layout(historyViewport)) == 140);
    manualHistory.set("#jump", value(false));
    manualHistory.apply_input(historyRouter.scroll(manualHistory.layout(historyViewport), 10, 10, -30));
    CHECK(offset(manualHistory.layout(historyViewport)) == 110);
    manualHistory.set("#jump", value(true));
    CHECK(offset(manualHistory.layout(historyViewport)) == 140);

    auto hiddenHistory =
        ctx.create("widgets.resizing_scroll", {{"$thumb_visible", value(false)}, {"$auto_jump", value(-1)}});
    resizeBody(hiddenHistory, 180);
    const auto& withoutThumb = hiddenHistory.layout(historyViewport);
    CHECK(!find(withoutThumb, "thumb"));
    CHECK(!get(withoutThumb, "history").scroll_horizontal);
    CHECK(offset(withoutThumb) == 80 && atEnd(withoutThumb));
    hiddenHistory.apply_input(historyRouter.scroll(withoutThumb, 10, 10, -20));
    CHECK(offset(hiddenHistory.layout(historyViewport)) == 60 &&
          !atEnd(hiddenHistory.layout(historyViewport)));
    hiddenHistory.set("#jump", value(true));
    CHECK(offset(hiddenHistory.layout(historyViewport)) == 80 &&
          atEnd(hiddenHistory.layout(historyViewport)));

    const auto flag = [](const frame& scene, std::string_view name, bool expected) {
        const auto* value = get(scene, "observer").property_bag.Find(name);
        return value && value->IsBool() && value->boolean == expected;
    };
    auto fittedBar = ctx.create("widgets.scrollbar_visibility");
    const auto& withRoom = fittedBar.layout(historyViewport);
    CHECK(!find(withRoom, "bar") && flag(withRoom, "#bar", false) && flag(withRoom, "#bottom", true));
    CHECK(close(get(withRoom, "window").bounds.width, 100));
    CHECK(close(get(withRoom, "body").bounds.height, 80));

    auto forcedBar = ctx.create("widgets.scrollbar_visibility", {{"$show_bar", value(1)}});
    const auto& forcedBarFrame = forcedBar.layout(historyViewport);
    CHECK(find(forcedBarFrame, "bar") && flag(forcedBarFrame, "#bar", true) &&
          flag(forcedBarFrame, "#bottom", true));
    CHECK(close(get(forcedBarFrame, "window").bounds.width, 70));
    CHECK(close(get(forcedBarFrame, "history").scroll_range, 10));

    auto growingBar = ctx.create("widgets.scrollbar_visibility", {{"$show_bar", value(1.0)}});
    auto overflowingSize = value::MakeArray();
    overflowingSize.array = {value("100%"), value("220px - 100%x")};
    growingBar.set("#body_size", overflowingSize);
    const auto& overflow = growingBar.layout(historyViewport);
    CHECK(find(overflow, "bar") && flag(overflow, "#bar", true) && flag(overflow, "#bottom", false));
    CHECK(close(get(overflow, "history").scroll_range, 50));
    growingBar.apply_input(historyRouter.scroll(overflow, 15, 15, 49.8f));
    const auto& aboveBottom = growingBar.layout(historyViewport);
    CHECK(flag(aboveBottom, "#bottom", false));
    growingBar.apply_input(historyRouter.scroll(aboveBottom, 15, 15, .125f));
    const auto& nearBottom = growingBar.layout(historyViewport);
    CHECK(flag(nearBottom, "#bottom", true));
    CHECK(close(offset(nearBottom), 49.925));
    growingBar.apply_input(historyRouter.scroll(nearBottom, 15, 15, -20));
    CHECK(flag(growingBar.layout(historyViewport), "#bottom", true));
    auto fittingSize = value::MakeArray();
    fittingSize.array = {value("100%"), value("180px - 100%x")};
    growingBar.set("#body_size", std::move(fittingSize));
    CHECK(!find(growingBar.layout(historyViewport), "bar"));
    CHECK(flag(growingBar.layout(historyViewport), "#bar", false));
    growingBar.set("#body_size", overflowingSize);
    CHECK(find(growingBar.layout(historyViewport), "bar"));
    CHECK(flag(growingBar.layout(historyViewport), "#bottom", true));

    auto batchedBar = ctx.create("widgets.scrollbar_visibility");
    batchedBar.set("#body_size", overflowingSize);
    const auto& beforeBatch = batchedBar.layout(historyViewport);
    CHECK(flag(beforeBatch, "#bottom", false));
    auto rapidScroll = historyRouter.scroll(beforeBatch, 15, 15, 50);
    const auto returnScroll = historyRouter.scroll(beforeBatch, 15, 15, -20);
    CHECK(rapidScroll.size() == 1 && returnScroll.size() == 1);
    rapidScroll.push_back(returnScroll.front());
    batchedBar.apply_input(rapidScroll);
    CHECK(close(offset(batchedBar.layout(historyViewport)), 30));
    CHECK(flag(batchedBar.layout(historyViewport), "#bottom", true));

    const auto hasTouchPhase = [](const auto& events, input_phase phase) {
        return std::ranges::any_of(events, [phase](const auto& event) {
            return event.phase == phase;
        });
    };
    const auto touchPage = [&](int height, bool allowFit, bool gestureEnabled) {
        auto page = ctx.create("widgets.resizing_scroll",
                               {{"$auto_jump", value(false)}, {"$elastic_fit", value(allowFit)}});
        page.set_input_mode(input_mode::touch);
        page.set("#gesture_control_enabled", value(gestureEnabled));
        resizeBody(page, height);
        return page;
    };
    auto tapping = touchPage(600, true, true);
    input_router touchRouter;
    const auto& beforeTap = tapping.layout(historyViewport);
    auto tapPress = touchRouter.press(beforeTap, 1, 10, 55);
    CHECK(hasTouchPhase(tapPress, input_phase::scroll_gesture_begin));
    tapping.apply_input(tapPress);
    const auto offAxis = touchRouter.move(tapping.layout(historyViewport), 1, 15, 55);
    CHECK(!hasTouchPhase(offAxis, input_phase::scroll_gesture_move));
    tapping.apply_input(touchRouter.move(tapping.layout(historyViewport), 1, 15, 50));
    CHECK(close(offset(tapping.layout(historyViewport)), 0));
    const auto tapRelease = touchRouter.release(tapping.layout(historyViewport), 1, 15, 50);
    CHECK(hasTouchPhase(tapRelease, input_phase::scroll_gesture_end) &&
          hasTouchPhase(tapRelease, input_phase::activate));
    tapping.apply_input(tapRelease);

    auto swiping = touchPage(600, true, true);
    swiping.apply_input(touchRouter.press(swiping.layout(historyViewport), 2, 10, 55));
    swiping.apply_input(touchRouter.move(swiping.layout(historyViewport), 2, 10, 45));
    swiping.update(.05);
    const float whileHeld = offset(swiping.layout(historyViewport));
    CHECK(close(whileHeld, 12.4924));
    swiping.apply_input(touchRouter.move(swiping.layout(historyViewport), 2, 10, 35));
    swiping.update(.05);
    const float beforeRelease = offset(swiping.layout(historyViewport));
    CHECK(beforeRelease > whileHeld);
    const auto swipeRelease = touchRouter.release(swiping.layout(historyViewport), 2, 10, 35);
    CHECK(hasTouchPhase(swipeRelease, input_phase::cancel) &&
          !hasTouchPhase(swipeRelease, input_phase::activate));
    swiping.apply_input(swipeRelease);
    swiping.set("#gesture_control_enabled", false);
    swiping.layout(historyViewport);
    swiping.update(.01);
    CHECK(offset(swiping.layout(historyViewport)) > beforeRelease);
    for (int i = 0; i < 250 && swiping.animating(); ++i) {
        swiping.update(.02);
        swiping.layout(historyViewport);
    }
    CHECK(!swiping.animating());

    auto stretching = touchPage(75, true, true);
    stretching.apply_input(touchRouter.press(stretching.layout(historyViewport), 3, 10, 55));
    stretching.apply_input(touchRouter.move(stretching.layout(historyViewport), 3, 10, 155));
    stretching.update(.25);
    const float stretched = offset(stretching.layout(historyViewport));
    CHECK(stretched >= -25.f && stretched < -1.f);
    stretching.apply_input(touchRouter.cancel(3));
    for (int i = 0; i < 250 && stretching.animating(); ++i) {
        stretching.update(.02);
        stretching.layout(historyViewport);
    }
    CHECK(!stretching.animating() && close(offset(stretching.layout(historyViewport)), 0));

    auto fitting = touchPage(75, false, true);
    const auto fitPress = touchRouter.press(fitting.layout(historyViewport), 4, 10, 55);
    CHECK(hasTouchPhase(fitPress, input_phase::scroll_gesture_begin));
    fitting.apply_input(fitPress);
    CHECK(!hasTouchPhase(touchRouter.move(fitting.layout(historyViewport), 4, 10, 45),
                         input_phase::scroll_gesture_move));
    resizeBody(fitting, 600);
    const auto growthDrag = touchRouter.move(fitting.layout(historyViewport), 4, 10, 44);
    const auto growthMotion =
        std::ranges::find(growthDrag, input_phase::scroll_gesture_move, &input_event::phase);
    CHECK(growthMotion != growthDrag.end() && close(growthMotion->wheel, 1));
    fitting.apply_input(growthDrag);
    const auto fitRelease = touchRouter.release(fitting.layout(historyViewport), 4, 10, 50);
    CHECK(hasTouchPhase(fitRelease, input_phase::scroll_gesture_end) &&
          hasTouchPhase(fitRelease, input_phase::activate));
    fitting.apply_input(fitRelease);
    auto disabledGesture = touchPage(600, true, false);
    const auto disabledPress = touchRouter.press(disabledGesture.layout(historyViewport), 5, 10, 55);
    CHECK(hasTouchPhase(disabledPress, input_phase::scroll_gesture_begin));
    disabledGesture.apply_input(disabledPress);
    CHECK(!hasTouchPhase(touchRouter.move(disabledGesture.layout(historyViewport), 5, 10, 50),
                         input_phase::scroll_gesture_move));
    disabledGesture.set("#gesture_control_enabled", value(1));
    CHECK(!hasTouchPhase(touchRouter.move(disabledGesture.layout(historyViewport), 5, 10, 49),
                         input_phase::scroll_gesture_move));
    disabledGesture.set("#gesture_control_enabled", true);
    const auto reenabled = touchRouter.move(disabledGesture.layout(historyViewport), 5, 10, 39);
    const auto resumed = std::ranges::find(reenabled, input_phase::scroll_gesture_move, &input_event::phase);
    CHECK(resumed != reenabled.end() && close(resumed->wheel, 10));
    disabledGesture.apply_input(reenabled);
    disabledGesture.set("#gesture_control_enabled", false);
    disabledGesture.layout(historyViewport);
    disabledGesture.update(.05);
    CHECK(close(offset(disabledGesture.layout(historyViewport)), 12.4924));
    CHECK(!hasTouchPhase(touchRouter.move(disabledGesture.layout(historyViewport), 5, 10, 36),
                         input_phase::scroll_gesture_move));
    disabledGesture.set("#gesture_control_enabled", true);
    const auto reenablingAgain = touchRouter.move(disabledGesture.layout(historyViewport), 5, 10, 34);
    const auto continued =
        std::ranges::find(reenablingAgain, input_phase::scroll_gesture_move, &input_event::phase);
    CHECK(continued != reenablingAgain.end() && close(continued->wheel, 2));
    disabledGesture.apply_input(touchRouter.cancel(5));

    auto hoverlessGesture = touchPage(600, true, true);
    hoverlessGesture.set_variable("$scroll_hover", value(false));
    const auto hoverlessPress = touchRouter.press(hoverlessGesture.layout(historyViewport), 15, 10, 55);
    CHECK(hasTouchPhase(hoverlessPress, input_phase::scroll_gesture_begin));
    hoverlessGesture.apply_input(hoverlessPress);
    CHECK(!hasTouchPhase(touchRouter.move(hoverlessGesture.layout(historyViewport), 15, 10, 45),
                         input_phase::scroll_gesture_move));
    hoverlessGesture.apply_input(touchRouter.cancel(15));

    auto repositioned = touchPage(600, true, true);
    input_router repositionRouter;
    repositioned.apply_input(repositionRouter.press(repositioned.layout(historyViewport), 16, 10, 55));
    repositioned.apply_input(repositionRouter.move(repositioned.layout(historyViewport), 16, 10, 45));
    repositioned.apply_input(repositionRouter.scroll(repositioned.layout(historyViewport), 10, 45, 40));
    CHECK(close(offset(repositioned.layout(historyViewport)), 40));
    repositioned.apply_input(repositionRouter.move(repositioned.layout(historyViewport), 16, 10, 35));
    repositioned.update(.05);
    CHECK(close(offset(repositioned.layout(historyViewport)), 52.4924));
    repositioned.set("#jump", true);
    CHECK(close(offset(repositioned.layout(historyViewport)), 500));
    repositioned.apply_input(repositionRouter.move(repositioned.layout(historyViewport), 16, 10, 65));
    repositioned.update(.05);
    CHECK(offset(repositioned.layout(historyViewport)) < 500);
    const auto repositionRelease = repositionRouter.release(repositioned.layout(historyViewport), 16, 10, 65);
    CHECK(hasTouchPhase(repositionRelease, input_phase::scroll_gesture_end) &&
          !hasTouchPhase(repositionRelease, input_phase::activate));
    repositioned.apply_input(repositionRelease);

    auto timedTouch = touchPage(600, true, true);
    input_router timedRouter;
    timedTouch.apply_input(timedRouter.scroll(timedTouch.layout(historyViewport), 10, 55, 100));
    timedTouch.apply_input(timedRouter.press(timedTouch.layout(historyViewport), 17, 10, 55));

    struct TimedMove {
        float distance;
        double elapsed;
        float expectedOffset;
    };

    // The target tick retains a partial 50 ms sample across a longer frame.
    constexpr TimedMove samples[]{
        {6, .02, 100}, {10, .05, 112.4924f}, {4, .01, 114.3493f}, {2, .04, 119.5673f}, {5, .02, 121.5788f}};
    float touchY = 55.f;
    for (const auto& sample : samples) {
        touchY -= sample.distance;
        timedTouch.apply_input(timedRouter.move(timedTouch.layout(historyViewport), 17, 10, touchY));
        timedTouch.update(sample.elapsed);
        CHECK(close(offset(timedTouch.layout(historyViewport)), sample.expectedOffset));
    }
    timedTouch.apply_input(timedRouter.release(timedTouch.layout(historyViewport), 17, 10, touchY));
    timedTouch.update(.01);
    CHECK(close(offset(timedTouch.layout(historyViewport)), 122.7588));
    timedTouch.update(.2);
    CHECK(close(offset(timedTouch.layout(historyViewport)), 142.1588));

    auto negativeSwipe = touchPage(600, true, true);
    input_router reverseRouter;
    negativeSwipe.apply_input(reverseRouter.scroll(negativeSwipe.layout(historyViewport), 10, 55, 100));
    negativeSwipe.apply_input(reverseRouter.press(negativeSwipe.layout(historyViewport), 19, 10, 55));
    negativeSwipe.apply_input(reverseRouter.move(negativeSwipe.layout(historyViewport), 19, 10, 65));
    negativeSwipe.update(.05);
    CHECK(close(offset(negativeSwipe.layout(historyViewport)), 87.5076));
    negativeSwipe.apply_input(reverseRouter.release(negativeSwipe.layout(historyViewport), 19, 10, 65));
    negativeSwipe.update(.01);
    CHECK(close(offset(negativeSwipe.layout(historyViewport)), 87.5076) && !negativeSwipe.animating());

    auto repressedTouch = touchPage(600, true, true);
    input_router repressRouter;
    repressedTouch.apply_input(repressRouter.scroll(repressedTouch.layout(historyViewport), 10, 55, 100));
    repressedTouch.apply_input(repressRouter.press(repressedTouch.layout(historyViewport), 18, 10, 55));
    repressedTouch.apply_input(repressRouter.move(repressedTouch.layout(historyViewport), 18, 10, 45));
    repressedTouch.update(.05);
    repressedTouch.apply_input(repressRouter.release(repressedTouch.layout(historyViewport), 18, 10, 45));
    repressedTouch.apply_input(repressRouter.press(repressedTouch.layout(historyViewport), 18, 10, 45));
    repressedTouch.apply_input(repressRouter.move(repressedTouch.layout(historyViewport), 18, 10, 42));
    repressedTouch.update(.01);
    CHECK(close(offset(repressedTouch.layout(historyViewport)), 112.2432));
    repressedTouch.apply_input(repressRouter.cancel(18));

    auto touchColumns = ctx.create("widgets.horizontal_scroll");
    touchColumns.set_input_mode(input_mode::touch);
    const auto columnsPress = touchRouter.press(touchColumns.layout(historyViewport), 6, 35, 25);
    CHECK(hasTouchPhase(columnsPress, input_phase::scroll_gesture_begin));
    touchColumns.apply_input(columnsPress);
    const auto columnsDrag = touchRouter.move(touchColumns.layout(historyViewport), 6, 25, 30);
    touchColumns.apply_input(columnsDrag);
    touchColumns.update(.05);
    const auto& columnFrame = touchColumns.layout(historyViewport);
    CHECK(close(get(columnFrame, "scroller").scroll_offset, 12.4924));
    CHECK(close(get(columnFrame, "columns").bounds.x, -7.375));
    CHECK(close(get(columnFrame, "columns").bounds.y, 5));
    touchColumns.apply_input(touchRouter.cancel(6));

    auto nestedTouch = ctx.create("widgets.touch_nested");
    nestedTouch.set_input_mode(input_mode::touch);
    input_router nestedTouchRouter;
    const auto gestureCount = [](const auto& events, input_phase phase) {
        return std::ranges::count(events, phase, &input_event::phase);
    };
    const auto nestedPress = nestedTouchRouter.press(nestedTouch.layout(historyViewport), 11, 30, 32);
    CHECK(gestureCount(nestedPress, input_phase::scroll_gesture_begin) == 2);
    nestedTouch.apply_input(nestedPress);
    const auto secondTouch = nestedTouchRouter.press(nestedTouch.layout(historyViewport), 12, 72, 32);
    CHECK(!hasTouchPhase(secondTouch, input_phase::scroll_gesture_begin));
    nestedTouchRouter.cancel(12);
    const auto nestedMove = nestedTouchRouter.move(nestedTouch.layout(historyViewport), 11, 30, 27);
    CHECK(gestureCount(nestedMove, input_phase::scroll_gesture_move) == 2);
    nestedTouch.apply_input(nestedMove);
    nestedTouch.update(.05);
    const auto& nestedMotionFrame = nestedTouch.layout(historyViewport);
    const auto outerOffset = get(nestedMotionFrame, "outer").scroll_offset;
    const auto innerOffset = get(nestedMotionFrame, "inner").scroll_offset;
    CHECK(outerOffset > 5 && close(outerOffset, innerOffset));
    const auto nestedTap = nestedTouchRouter.release(nestedMotionFrame, 11, 30, 27);
    CHECK(gestureCount(nestedTap, input_phase::scroll_gesture_end) == 2 &&
          hasTouchPhase(nestedTap, input_phase::activate));
    nestedTouch.apply_input(nestedTap);

    auto interruptedTouch = ctx.create("widgets.touch_nested");
    interruptedTouch.set_input_mode(input_mode::touch);
    interruptedTouch.apply_input(
        nestedTouchRouter.press(interruptedTouch.layout(historyViewport), 13, 30, 32));
    interruptedTouch.set_variable("$show_nested", value(false));
    const auto& withoutInner = interruptedTouch.layout(historyViewport);
    const auto innerEnd = nestedTouchRouter.reconcile(withoutInner);
    CHECK(innerEnd.size() == 1 && innerEnd.front().phase == input_phase::scroll_gesture_end &&
          innerEnd.front().path.ends_with("/inner"));
    interruptedTouch.apply_input(innerEnd);
    const auto outerMove = nestedTouchRouter.move(withoutInner, 13, 30, 22);
    CHECK(gestureCount(outerMove, input_phase::scroll_gesture_move) == 1);
    interruptedTouch.apply_input(outerMove);
    const auto outerSwipe = nestedTouchRouter.release(withoutInner, 13, 30, 22);
    CHECK(gestureCount(outerSwipe, input_phase::scroll_gesture_end) == 1 &&
          hasTouchPhase(outerSwipe, input_phase::cancel) &&
          !hasTouchPhase(outerSwipe, input_phase::activate));

    auto touchThumb = ctx.create("widgets.touch_nested");
    touchThumb.set_input_mode(input_mode::touch);
    auto thumbPress = nestedTouchRouter.press(touchThumb.layout(historyViewport), 14, 110, 12);
    CHECK(gestureCount(thumbPress, input_phase::scroll_gesture_begin) == 1);
    touchThumb.apply_input(thumbPress);
    auto thumbMotion = nestedTouchRouter.move(touchThumb.layout(historyViewport), 14, 110, 22);
    CHECK(!hasTouchPhase(thumbMotion, input_phase::scroll_gesture_move));
    CHECK(std::ranges::count(thumbMotion, "#scroll_offset", &input_event::property) == 1);
    touchThumb.apply_input(thumbMotion);
    CHECK(get(touchThumb.layout(historyViewport), "outer").scroll_offset > 0);
    touchThumb.apply_input(nestedTouchRouter.cancel(14));

    auto fading = ctx.create("widgets.scrollbar_visibility",
                             {{"$touch_bar", value(true)}, {"$thumb_initial", value(false)}});
    fading.set_input_mode(input_mode::touch);
    fading.set("#body_size", overflowingSize);
    CHECK(!find(fading.layout(historyViewport), "thumb"));
    fading.apply_input(touchRouter.press(fading.layout(historyViewport), 7, 15, 15));
    const auto& activeBar = fading.layout(historyViewport);
    CHECK(find(activeBar, "thumb") && flag(activeBar, "#bar", true));
    const auto* isThumb = get(activeBar, "thumb").property_bag.Find("#is_scroll_bar_box");
    CHECK(isThumb && isThumb->BoolOr(false));
    CHECK(close(get(activeBar, "art").alpha, 1));
    CHECK(close(get(activeBar, "ink").alpha, .5));
    CHECK(close(get(activeBar, "detail").alpha, 1));
    fading.update(.6);
    CHECK(close(get(fading.layout(historyViewport), "art").alpha, 1));
    fading.apply_input(touchRouter.release(fading.layout(historyViewport), 7, 15, 15));
    CHECK(fading.animating());
    fading.update(.4);
    const auto& duringFade = fading.layout(historyViewport);
    CHECK(close(get(duringFade, "art").alpha, .6) && close(get(duringFade, "ink").alpha, .3));
    CHECK(close(get(duringFade, "detail").alpha, .6) && close(get(duringFade, "rail").alpha, .7));
    CHECK(flag(duringFade, "#bar", true));
    fading.apply_input(touchRouter.press(duringFade, 8, 15, 15));
    CHECK(close(get(fading.layout(historyViewport), "art").alpha, 1));
    fading.apply_input(touchRouter.cancel(8));
    fading.update(.8);
    CHECK(close(get(fading.layout(historyViewport), "art").alpha, .2));
    fading.update(.21);
    const auto& afterFade = fading.layout(historyViewport);
    CHECK(!fading.animating() && !find(afterFade, "thumb") && flag(afterFade, "#bar", false));
    CHECK(find(afterFade, "bar") && close(get(afterFade, "rail").alpha, .7));
    fading.apply_input(touchRouter.press(afterFade, 9, 15, 15));
    CHECK(close(get(fading.layout(historyViewport), "art").alpha, 1));
    fading.apply_input(touchRouter.cancel(9));

    auto movingBar = ctx.create("widgets.scrollbar_visibility",
                                {{"$touch_bar", value(true)}, {"$gesture_scroll", value(true)}});
    movingBar.set_input_mode(input_mode::touch);
    resizeBody(movingBar, 500);
    movingBar.apply_input(touchRouter.press(movingBar.layout(historyViewport), 10, 15, 70));
    movingBar.apply_input(touchRouter.move(movingBar.layout(historyViewport), 10, 15, 55));
    movingBar.update(.05);
    movingBar.apply_input(touchRouter.release(movingBar.layout(historyViewport), 10, 15, 55));
    movingBar.update(.01);
    const auto& coasting = movingBar.layout(historyViewport);
    CHECK(offset(coasting) > 15 && close(get(coasting, "art").alpha, 1));
    movingBar.update(.1);
    CHECK(close(get(movingBar.layout(historyViewport), "art").alpha, 1));
    for (int i = 0; i < 250 && movingBar.animating(); ++i) {
        movingBar.update(.02);
        movingBar.layout(historyViewport);
    }
    CHECK(!movingBar.animating() && !find(movingBar.layout(historyViewport), "thumb"));

    auto nestedWheel = ctx.create("widgets.wheel_routing");
    const extent wheelViewport{240, 120};
    input_router wheelScrollRouter;
    const auto& nestedStart = nestedWheel.layout(wheelViewport);
    CHECK(wheelScrollRouter.scroll(nestedStart, 6, 6, 15).empty());
    const auto overlap = wheelScrollRouter.scroll(nestedStart, 30, 25, 300);
    CHECK(overlap.size() == 1 && overlap.front().path.ends_with("/outer"));
    nestedWheel.apply_input(overlap);
    const auto& atLimit = nestedWheel.layout(wheelViewport);
    CHECK(close(get(atLimit, "outer").scroll_offset, 150));
    CHECK(close(get(atLimit, "inner_at_end").bounds.y, 9));
    const auto beyondLimit = wheelScrollRouter.scroll(atLimit, 30, 25, 15);
    CHECK(beyondLimit.size() == 1 && beyondLimit.front().path.ends_with("/outer"));
    nestedWheel.apply_input(beyondLimit);
    CHECK(close(get(nestedWheel.layout(wheelViewport), "inner_at_end").scroll_offset, 0));
    const auto onTrack = wheelScrollRouter.scroll(nestedWheel.layout(wheelViewport), 117, 20, -35);
    CHECK(onTrack.size() == 1 && onTrack.front().path.ends_with("/outer"));
    nestedWheel.apply_input(onTrack);
    CHECK(close(get(nestedWheel.layout(wheelViewport), "outer").scroll_offset, 115));

    auto fittingOuter = ctx.create("widgets.wheel_routing", {{"$outer_height", value(80)}});
    const auto& fittingFrame = fittingOuter.layout(wheelViewport);
    const auto fittingScroll = wheelScrollRouter.scroll(fittingFrame, 30, 25, 35);
    CHECK(fittingScroll.size() == 1 && fittingScroll.front().path.ends_with("/outer"));
    fittingOuter.apply_input(fittingScroll);
    CHECK(close(get(fittingOuter.layout(wheelViewport), "outer").scroll_offset, 0) &&
          close(get(fittingOuter.layout(wheelViewport), "inner").scroll_offset, 0));

    auto anywhereWheel = ctx.create("widgets.wheel_routing", {{"$route_anywhere", value(1)}});
    const auto routed = wheelScrollRouter.scroll(anywhereWheel.layout(wheelViewport), 150, 15, 15);
    CHECK(routed.size() == 1 && routed.front().path.ends_with("/outer"));
    auto regularWheel = ctx.create("widgets.wheel_routing",
                                   {{"$route_anywhere", value(1.0)}, {"$track_active", value(false)}});
    const auto& regularFrame = regularWheel.layout(wheelViewport);
    CHECK(wheelScrollRouter.scroll(regularFrame, 117, 20, 15).empty());
    const auto edgeWheel = wheelScrollRouter.wheel(regularFrame, 73, 89, 0, -2);
    CHECK(edgeWheel.size() == 1 && edgeWheel.front().path.ends_with("/outer") &&
          close(edgeWheel.front().wheel, 14));
    const auto peerWheel = wheelScrollRouter.wheel(regularFrame, 150, 15, 0, -2);
    CHECK(peerWheel.size() == 1 && peerWheel.front().path.ends_with("/peer") &&
          close(peerWheel.front().wheel, 14));
    const auto rawHorizontal = wheelScrollRouter.wheel(touchColumns.layout(historyViewport), 35, 25, 3, -2);
    CHECK(rawHorizontal.size() == 1 && close(rawHorizontal.front().wheel, 3));

    auto hoveredWheel = ctx.create("widgets.wheel_routing");
    const auto& hoveredFrame = hoveredWheel.layout(wheelViewport);
    input_router hoverRouter;
    const auto entered = hoverRouter.move(hoveredFrame, 1, 30, 25);
    CHECK(entered.size() == 1 && entered.front().path.ends_with("/inner/window/body/row"));
    const auto onInner = hoverRouter.wheel(hoveredFrame, 30, 25, 0, -2);
    CHECK(onInner.size() == 1 && onInner.front().path.ends_with("/inner") &&
          close(onInner.front().wheel, 14));
    const auto fromOutside = hoverRouter.scroll(hoveredFrame, 150, 15, 15);
    CHECK(fromOutside.size() == 1 && fromOutside.front().path.ends_with("/inner"));
    hoveredWheel.apply_input(fromOutside);
    const auto& innerMoved = hoveredWheel.layout(wheelViewport);
    CHECK(close(get(innerMoved, "inner").scroll_offset, 15) &&
          close(get(innerMoved, "outer").scroll_offset, 0));
    hoverRouter.leave();
    const auto afterLeave = hoverRouter.scroll(innerMoved, 150, 15, 15);
    CHECK(afterLeave.size() == 1 && afterLeave.front().path.ends_with("/peer"));

    input_router focusOnly;
    auto unscrolledWheel = ctx.create("widgets.wheel_routing");
    const auto& unscrolledFrame = unscrolledWheel.layout(wheelViewport);
    focusOnly.press(unscrolledFrame, 1, 30, 25);
    CHECK(focusOnly.focused().ends_with("/inner/window/body/row"));
    const auto withoutHover = focusOnly.scroll(unscrolledFrame, 30, 25, 15);
    CHECK(withoutHover.size() == 1 && withoutHover.front().path.ends_with("/outer"));

    const auto tryHover = [&](bindings variables) {
        auto view = ctx.create("widgets.wheel_routing", std::move(variables));
        const auto& frame = view.layout(wheelViewport);
        input_router router;
        const auto hover = router.move(frame, 1, 30, 25);
        if (hover.size() != 1 || !hover.front().path.ends_with("/inner/window/body/row"))
            throw std::runtime_error("expected the inner row to receive hover");
        return router.scroll(frame, 30, 25, 15);
    };
    const auto globalHover = tryHover({{"$inner_global", value(1)}});
    CHECK(globalHover.size() == 1 && globalHover.front().path.ends_with("/outer"));
    const auto outsideCenter = tryHover({{"$inner_width", value(25)}});
    CHECK(outsideCenter.size() == 1 && outsideCenter.front().path.ends_with("/outer"));
    const auto bypassCenter = tryHover({{"$inner_width", value(25)}, {"$inner_anywhere", value(true)}});
    CHECK(bypassCenter.size() == 1 && bypassCenter.front().path.ends_with("/inner"));

    const extent modalWheelViewport{280, 130};
    auto modalWheel = ctx.create("widgets.wheel_modals", {{"$background_anywhere", value(true)}});
    input_router modalScrollRouter;
    const auto route = [&](float x, float y) {
        return modalScrollRouter.scroll(modalWheel.layout(modalWheelViewport), x, y, 15);
    };
    const auto firstModal = route(110, 30);
    CHECK(firstModal.size() == 1 && firstModal.front().path.ends_with("/first_list"));
    CHECK(route(20, 30).empty() && route(200, 30).empty() && route(110, 90).empty());
    modalWheel.set_variable("$inline", value(1));
    for (const auto& events : {route(110, 30), route(110, 90), route(200, 30)})
        CHECK(events.size() == 1 && events.front().path.ends_with("/background"));
    modalWheel.set_variable("$background_anywhere", value(false));
    const auto inlineChild = route(110, 90);
    CHECK(inlineChild.size() == 1 && inlineChild.front().path.ends_with("/child_list"));
    modalWheel.set_variable("$inline", value(1.0));
    CHECK(route(110, 90).empty());
    modalWheel.set_variable("$decoration", value(true));
    const auto behindDecoration = route(110, 30);
    CHECK(behindDecoration.size() == 1 && behindDecoration.front().path.ends_with("/first_list"));
    modalWheel.set_variable("$second_layer", value(4));
    CHECK(route(110, 30).empty());
    const auto higherModal = route(200, 30);
    CHECK(higherModal.size() == 1 && higherModal.front().path.ends_with("/second_list"));
    modalWheel.set_variable("$second_layer", value(3));
    modalWheel.set("#first_modal", value(false));
    const auto modalAfterBinding = route(200, 30);
    CHECK(modalAfterBinding.size() == 1 && modalAfterBinding.front().path.ends_with("/second_list"));
    CHECK(route(110, 30).empty());
    modalWheel.set("#first_modal", value(true));
    const auto boundModal = route(110, 30);
    CHECK(boundModal.size() == 1 && boundModal.front().path.ends_with("/first_list"));
    modalWheel.set("#first_modal", value(1));
    CHECK(route(110, 30).empty() && route(200, 30).size() == 1);
    modalWheel.set("#first_modal", value{});
    CHECK(route(110, 30).empty() && route(200, 30).size() == 1);
    modalWheel.set_variable("$first_modal", value(false));
    modalWheel.set_variable("$inline", value(true));
    CHECK(route(20, 30).empty());
    const auto inlineAlone = route(200, 30);
    CHECK(inlineAlone.size() == 1 && inlineAlone.front().path.ends_with("/second_list"));

    auto hoverModal = ctx.create("widgets.wheel_routing", {{"$inner_row_modal", value(true)}});
    const auto& hoverModalFrame = hoverModal.layout(wheelViewport);
    CHECK(modalScrollRouter.scroll(hoverModalFrame, 30, 25, 15).empty());
    const auto modalRow = modalScrollRouter.move(hoverModalFrame, 1, 30, 25);
    CHECK(modalRow.size() == 1 && modalRow.front().path.ends_with("/inner/window/body/row"));
    const auto hoveredFromModal = modalScrollRouter.scroll(hoverModalFrame, 30, 25, 15);
    CHECK(hoveredFromModal.size() == 1 && hoveredFromModal.front().path.ends_with("/inner"));

    value galleryDocument;
    std::string galleryError;
    CHECK(value::Parse(R"({
        "namespace":"gallery",
        "cycler":{"next_sub_page_button_name":"button.gallery_next","prev_sub_page_button_name":"button.gallery_prev",
            "button_mappings":[{"from_button_id":"button.menu_tab_right","to_button_id":"button.gallery_next",
                "mapping_type":"global","scope":"view"}]},
        "page":{"type":"screen","controls":[
            {"caption@gallery.cycler":{"type":"label_cycler","text_labels":["gallery.first","Wider caption","Last"],
                "size":["default","default"]}},
            {"picture@gallery.cycler":{"type":"image_cycler","images":[
                {"texture_path":"textures/first","texture_file_system":"InAppPackage"},
                "textures/ignored",{},{"texture_path":"textures/second"}],
                "size":["default","default"]}},
            {"empty@gallery.cycler":{"type":"label_cycler","text_labels":[],"text":"Empty"}},
            {"mixed":{"type":"label_cycler","text_labels":[true,19,"Done"],"localize":false,
                "next_sub_page_button_name":"button.mixed_next"}},
            {"disabled@gallery.cycler":{"type":"label_cycler","text_labels":["Still","Moved"],"enabled":false}},
            {"next":{"type":"button","size":[15,15],"anchor_from":"top_left","anchor_to":"top_left",
                "button_mappings":[{"from_button_id":"button.menu_select","to_button_id":"button.gallery_next",
                    "mapping_type":"pressed"}]}}
        ]}
    })",
                       galleryDocument, galleryError));
    auto gallery = ctx.create_document(galleryDocument, "gallery.page");
    services galleryServices;
    galleryServices.localize = [](const std::string& key) {
        return key == "gallery.first" ? std::string("Start") : key;
    };
    galleryServices.textureSize = [](const std::string& path, int& w, int& h) {
        w = path == "textures/first" ? 9 : 17;
        h = 11;
        return true;
    };
    gallery.set_services(galleryServices);
    const auto& initialGallery = gallery.layout(viewport);
    CHECK(get(initialGallery, "caption").text == "Start");
    CHECK(get(initialGallery, "picture").properties.Find("texture")->string == "textures/first");
    CHECK(get(initialGallery, "picture").bounds.width == 9);
    CHECK(std::ranges::any_of(initialGallery.draws, [&](const auto& draw) {
        return draw.kind == command_kind::label &&
               initialGallery.controls[draw.control_index].id == "caption";
    }));
    CHECK(std::ranges::any_of(initialGallery.draws, [&](const auto& draw) {
        return draw.kind == command_kind::image &&
               initialGallery.controls[draw.control_index].id == "picture";
    }));
    const auto narrowCaption = get(initialGallery, "caption").bounds.width;
    input_router galleryRouter;
    gallery.apply_input(galleryRouter.press(initialGallery, 1, 5, 5));
    gallery.apply_input(galleryRouter.release(gallery.layout(viewport), 1, 5, 5));
    const auto& advanced = gallery.layout(viewport);
    CHECK(get(advanced, "caption").text == "Wider caption" &&
          get(advanced, "caption").bounds.width > narrowCaption);
    const auto& secondImage = get(advanced, "picture");
    CHECK(secondImage.properties.Find("texture")->string == "textures/second" &&
          secondImage.bounds.width == 17);
    CHECK(secondImage.properties.Find("texture_file_system")->string == "InUserPackage");
    gallery.fire("button.menu_tab_right");
    CHECK(get(gallery.layout(viewport), "caption").text == "Last");
    CHECK(get(gallery.layout(viewport), "picture").properties.Find("texture")->string == "textures/first");
    gallery.fire("button.gallery_next");
    CHECK(get(gallery.layout(viewport), "caption").text == "Start");
    gallery.fire("button.gallery_prev");
    gallery.fire("button.gallery_prev");
    CHECK(get(gallery.layout(viewport), "caption").text == "Wider caption");
    CHECK(get(gallery.layout(viewport), "disabled").text == "Still");
    CHECK(get(gallery.layout(viewport), "empty").text == "Empty");
    CHECK(get(gallery.layout(viewport), "mixed").text == "true");
    gallery.fire("button.mixed_next");
    CHECK(get(gallery.layout(viewport), "mixed").text.empty());
    gallery.fire("button.mixed_next");
    CHECK(get(gallery.layout(viewport), "mixed").text == "Done");

    value indicatorDocument;
    CHECK(value::Parse(R"({
        "namespace":"tour",
        "dot":{
            "type":"panel","size":["fill","100%"],"controls":[
                {"art":{"type":"panel","controls":[
                    {"lit":{"type":"image","texture":"textures/lit","visible":false,"size":[4,4]}},
                    {"dim":{"type":"image","texture":"textures/dim","size":[3,3]}}
                ]}}
            ]
        },
        "indicator":{
            "type":"grid_page_indicator","size":[60,10],"anchor_from":"top_left","anchor_to":"top_left",
            "grid_item_template":"tour.dot","grid_item_when_current":"lit","grid_item_when_not_current":"dim"
        },
        "page":{"type":"screen","controls":[
            {"dots@tour.indicator":{"cycler_manager_size_control_target":"host",
                "collection_name":"steps","grid_dimensions":[1,2],"grid_fill_direction":"vertical"}},
            {"missing@tour.indicator":{"cycler_manager_size_control_target":"unknown"}},
            {"empty_dots@tour.indicator":{"cycler_manager_size_control_target":"empty"}},
            {"side":{"type":"panel","controls":[
                {"host":{"type":"label_cycler","text_labels":["Start","Middle","End"],"localize":false,
                    "next_sub_page_button_name":"button.tour_next","prev_sub_page_button_name":"button.tour_prev"}},
                {"empty":{"type":"label_cycler","text_labels":[]}}
            ]}}
        ]}
    })",
                       indicatorDocument, galleryError));
    auto tour = ctx.create_document(indicatorDocument, "tour.page");
    const auto& start = tour.layout(viewport);
    CHECK(get(start, "dots").cycle_pages == 3 && get(start, "dots").cycle_page == 0);
    CHECK(get(start, "empty_dots").cycle_pages == 0 && get(start, "missing").cycle_pages == 0);
    CHECK(std::ranges::count_if(start.controls, [](const auto& cell) {
              return cell.id == "dot";
          }) == 3);
    for (int i = 0; i < 3; ++i) {
        const auto& dot = get(start, "dot", i);
        CHECK(dot.collection == "steps" && close(dot.bounds.x, i * 20) && close(dot.bounds.y, 0) &&
              close(dot.bounds.width, 20) && close(dot.bounds.height, 10));
        CHECK(find(start, i == 0 ? "lit" : "dim", i) && !find(start, i == 0 ? "dim" : "lit", i));
    }
    tour.fire("button.tour_next");
    const auto& middle = tour.layout(viewport);
    CHECK(get(middle, "dots").cycle_page == 1 && get(middle, "host").text == "Middle");
    CHECK(find(middle, "dim", 0) && find(middle, "lit", 1) && find(middle, "dim", 2));
    CHECK(!find(middle, "lit", 0) && !find(middle, "dim", 1) && !find(middle, "lit", 2));
    tour.fire("button.tour_prev");
    tour.fire("button.tour_prev");
    const auto& end = tour.layout(viewport);
    CHECK(get(end, "dots").cycle_page == 2 && get(end, "host").text == "End" && find(end, "lit", 2));
    tour.fire("button.tour_next");
    CHECK(find(tour.layout(viewport), "lit", 0));

    value tooltipDocument;
    CHECK(value::Parse(R"({
        "namespace":"hints",
        "trigger":{"type":"tooltip_trigger","tooltip_area":"limit","tooltip_top_content_control":"above",
            "tooltip_bottom_content_control":"below","size":[15,10],"layer":3,
            "anchor_from":"top_left","anchor_to":"top_left"},
        "item":{"type":"panel","size":[60,48],"anchor_from":"top_left","anchor_to":"top_left",
            "$top_y|default":10,"$secondary_focus|default":false,
            "controls":[
                {"limit":{"type":"panel","size":[60,30],"offset":[0,10],
                    "anchor_from":"top_left","anchor_to":"top_left"}},
                {"behind":{"type":"button","size":[40,10],"offset":[0,18],
                    "anchor_from":"top_left","anchor_to":"top_left"}},
                {"primary@hints.trigger":{"offset":[0,18],"consume_hover_events":false}},
                {"secondary@hints.trigger":{"offset":[20,18],"focus_enabled":"$secondary_focus",
                    "focus_change_right":"next"}},
                {"above":{"type":"label","text":"Above","visible":false,"size":[30,8],"offset":[0,"$top_y"],
                    "anchor_from":"top_left","anchor_to":"top_left"}},
                {"below":{"type":"label","text":"Below","visible":true,"size":[30,8],"offset":[0,29],
                    "anchor_from":"top_left","anchor_to":"top_left"}}
            ]},
        "page":{"type":"screen","controls":[
            {"first@hints.item":{}},
            {"second@hints.item":{"offset":[60,0],"$top_y":9,"$secondary_focus":true}},
            {"next":{"type":"button","size":[15,10],"offset":[95,18],"focus_identifier":"next",
                "focus_enabled":true,"anchor_from":"top_left","anchor_to":"top_left"}},
            {"orphan@hints.trigger":{"offset":[0,60],"tooltip_area":"missing",
                "tooltip_top_content_control":"orphan_top","tooltip_bottom_content_control":"orphan_bottom"}},
            {"orphan_top":{"type":"label","text":"Needs an area","visible":false}},
            {"orphan_bottom":{"type":"label","text":"Needs an area","visible":false}}
        ]}
    })",
                       tooltipDocument, galleryError));
    auto hints = ctx.create_document(tooltipDocument, "hints.page");
    input_router hintRouter;
    const auto& quiet = hints.layout(viewport);
    CHECK(!find(quiet, "above") && !find(quiet, "below"));
    hints.apply_input(hintRouter.move(quiet, 0, 5, 23));
    const auto& above = hints.layout(viewport);
    CHECK(get(above, "above").bounds.x == 0 && get(above, "above").bounds.y == 10 && !find(above, "below"));
    CHECK(get(above, "behind").property_bag.Find("#hovered")->BoolOr(false));
    hints.apply_input(hintRouter.move(above, 0, 25, 23));
    const auto& shared = hints.layout(viewport);
    CHECK(find(shared, "above") && !get(shared, "behind").property_bag.Find("#hovered")->BoolOr(false));
    hints.apply_input(hintRouter.move(shared, 0, 65, 23));
    const auto& below = hints.layout(viewport);
    CHECK(get(below, "below").bounds.x == 60 && get(below, "below").bounds.y == 29 && !find(below, "above"));
    hints.apply_input(hintRouter.leave());
    CHECK(!find(hints.layout(viewport), "above") && !find(hints.layout(viewport), "below"));
    hints.apply_input(hintRouter.press(hints.layout(viewport), 1, 85, 23));
    hints.apply_input(hintRouter.release(hints.layout(viewport), 1, 85, 23));
    const auto& focusedHint = hints.layout(viewport);
    CHECK(find(focusedHint, "below") && hintRouter.focused() != "");
    hints.apply_input(hintRouter.navigate(focusedHint, focus_direction::right));
    CHECK(!find(hints.layout(viewport), "below"));
    hints.apply_input(hintRouter.move(hints.layout(viewport), 0, 5, 65));
    const auto& withoutArea = hints.layout(viewport);
    CHECK(get(withoutArea, "orphan").property_bag.Find("#hovered")->BoolOr(false));
    CHECK(!find(withoutArea, "orphan_top") && !find(withoutArea, "orphan_bottom"));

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
        if (change == events.end() || change->data.Integer() != slice ||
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
               event.data.Integer() == 0;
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
    CHECK(analog.size() == 1 && analog[0].action == "button.swatch_analog" && analog[0].data.Integer() == 1);
    palette.apply_input(analog);
    CHECK(find(palette.layout({160, 100}), "yellow"));
    palette.apply_input(wheelRouter.analog(palette.layout({160, 100}), 81, 50));
    CHECK(find(palette.layout({160, 100}), "plain"));
    CHECK(wheelRouter.activate(palette.layout({160, 100})).empty());
    CHECK(palette.set_input_mode(input_mode::motion_controller));
    CHECK(wheelRouter.analog(palette.layout({160, 100}), 145, 40).empty());
    const auto motion = wheelRouter.analog(palette.layout({160, 100}), 60, 15);
    CHECK(motion.size() == 1 && motion[0].action == "button.swatch_hover" && motion[0].data.Integer() == 0);
    palette.apply_input(motion);
    CHECK(palette.set_input_mode(input_mode::gamepad));
    palette.set_variable("$deflection", value(false));
    const auto undeflected = wheelRouter.analog(palette.layout({160, 100}), 145, 40);
    CHECK(undeflected.size() == 1 && undeflected[0].action == "button.swatch_hover" &&
          undeflected[0].data.Integer() == -1);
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
          centered[0].data.Integer() == 1);
    popup.apply_input(centered);
    const auto neutral = popupRouter.analog(popup.layout(popupView), 120, 80);
    CHECK(neutral.size() == 1 && neutral[0].action == "button.map_hover" && neutral[0].data.Integer() == -1);
    popup.apply_input(neutral);
    popup.set_variable("$is_modal", value(false));
    CHECK(popupRouter.analog(popup.layout(popupView), 122, 80).empty());
    const auto local = popupRouter.analog(popup.layout(popupView), 25, 10);
    CHECK(local.size() == 1 && local[0].action == "button.map_hover" && local[0].data.Integer() == 0);

    std::cout << "Custom slider art, bindings, horizontal/vertical drag, collection isolation, text, toggle "
                 "and scrolling, cyclers, page indicators, tooltips, and selection wheels passed\n";
}
