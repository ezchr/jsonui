#include <jsonui/jsonui.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace jsonui;

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition))                                                                                    \
            throw std::runtime_error("line " + std::to_string(__LINE__) + ": " #condition);                    \
    } while (false)

namespace {
const control* find(const frame& scene, std::string_view id) {
    const auto i = std::ranges::find(scene.controls, id, &control::id);
    return i == scene.controls.end() ? nullptr : &*i;
}

const control& get(const frame& scene, std::string_view id) {
    const auto* node = find(scene, id);
    if (!node)
        throw std::runtime_error("missing test control: " + std::string(id));
    return *node;
}

bool has(const std::vector<input_event>& events, input_phase phase) {
    return std::ranges::find(events, phase, &input_event::phase) != events.end();
}

bool close(float a, float b) {
    return std::abs(a - b) < .001f;
}

void touch(context& ctx, const value& source) {
    constexpr extent viewport{120, 110};
    auto page = ctx.create_document(source, "original.gestures");
    page.set_input_mode(input_mode::touch);
    page.set("#gesture_control_enabled", true);
    input_router router;
    const auto layout = [&]() -> const frame& { return page.layout(viewport); };

    CHECK(!find(layout(), "outer_thumb"));
    const auto down = router.press(layout(), 1, 15, 50);
    CHECK(std::ranges::count(down, input_phase::scroll_gesture_begin, &input_event::phase) == 2);
    page.apply_input(down);
    CHECK(close(get(layout(), "ink").alpha, .5f));
    CHECK(get(layout(), "outer").property_bag.Find("#scroll_bar_visible")->BoolOr());

    auto second = router.press(layout(), 2, 15, 50);
    CHECK(!has(second, input_phase::scroll_gesture_begin));
    page.apply_input(second);
    page.apply_input(router.cancel(2));
    CHECK(!has(router.move(layout(), 1, 18, 50), input_phase::scroll_gesture_move));

    page.apply_input(router.move(layout(), 1, 18, 45));
    auto tap = router.release(layout(), 1, 18, 45);
    CHECK(has(tap, input_phase::activate));
    page.apply_input(tap);
    page.update(.4);
    // Fling was not sampled before the release. The thumb can fade as soon as the motion settles.
    for (int i = 0; i < 250 && page.animating(); ++i) {
        page.update(.02);
        layout();
    }
    CHECK(!find(layout(), "outer_thumb"));
    CHECK(!get(layout(), "outer").property_bag.Find("#scroll_bar_visible")->BoolOr());

    auto swipe = ctx.create_document(source, "original.gestures");
    swipe.set_input_mode(input_mode::touch);
    swipe.set("#gesture_control_enabled", true);
    const auto frame = [&]() -> const jsonui::frame& { return swipe.layout(viewport); };
    swipe.apply_input(router.press(frame(), 3, 15, 50));
    swipe.apply_input(router.move(frame(), 3, 15, 40));
    CHECK(close(get(frame(), "outer").scroll_offset, 0));
    swipe.update(.05);
    CHECK(close(get(frame(), "outer").scroll_offset, 12.4924f));
    CHECK(close(get(frame(), "inner").scroll_offset, 12.4924f));
    auto release = router.release(frame(), 3, 15, 40);
    CHECK(!has(release, input_phase::activate) && has(release, input_phase::cancel));
    swipe.apply_input(release);
    swipe.update(.01);
    CHECK(get(frame(), "outer").scroll_offset > 12.4924f);

    auto elastic = ctx.create_document(source, "original.gestures");
    elastic.set_input_mode(input_mode::touch);
    elastic.set("#gesture_control_enabled", true);
    elastic.apply_input(router.press(elastic.layout(viewport), 4, 15, 30));
    elastic.apply_input(router.move(elastic.layout(viewport), 4, 15, 100));
    elastic.update(.25);
    const auto stretched = get(elastic.layout(viewport), "outer").scroll_offset;
    CHECK(stretched >= -25.f && stretched < -1.f);
    elastic.apply_input(router.cancel(4));
    for (int i = 0; i < 250 && elastic.animating(); ++i) {
        elastic.update(.02);
        elastic.layout(viewport);
    }
    CHECK(!elastic.animating());
    CHECK(close(get(elastic.layout(viewport), "outer").scroll_offset, 0.f));
}

void text(context& ctx, const value& source) {
    constexpr extent viewport{140, 110};
    auto page = ctx.create_document(source, "original.edits");
    page.set("#content", value(""));
    input_router router;
    const auto layout = [&]() -> const frame& { return page.layout(viewport); };
    const auto edit = [&](std::vector<input_event> events) {
        auto notifications = page.apply_input_and_collect(events);
        layout();
        return notifications;
    };
    CHECK(find(layout(), "hint"));
    page.apply_input(router.move(layout(), 0, 5, 6));
    CHECK(get(layout(), "hint").properties.Find("color")->ArrayOrEmpty()[0].NumberOr() == .25);
    auto selected = edit(router.press(layout(), 0, 5, 6));
    CHECK(selected.size() == 1 && selected[0].phase == input_phase::text_selection &&
          selected[0].action == "field" && selected[0].data.BoolOr());
    CHECK(!find(layout(), "hint"));
    CHECK(get(layout(), "field").property_bag.Find("#text_edit_selected")->BoolOr());

    edit(router.text(layout(), "a😀"));
    CHECK(get(layout(), "field").text == "a😀");
    edit(router.text(layout(), "bcd"));
    CHECK(get(layout(), "field").text == "a😀");
    edit(router.text(layout(), "bc"));
    CHECK(get(layout(), "field").text == "a😀bc");
    auto submitted = edit(router.text(layout(), "\rignored"));
    CHECK(submitted.size() == 1 && submitted[0].phase == input_phase::text_submit &&
          submitted[0].action == "field" && submitted[0].text == "a😀bc");
    CHECK(!router.editing().empty());

    edit(router.key(layout(), edit_key::left));
    edit(router.key(layout(), edit_key::left, true));
    edit(router.text(layout(), "Z"));
    CHECK(get(layout(), "field").text == "a😀Zc");
    edit(router.replace_text(layout(), "x🦋yzq"));
    CHECK(get(layout(), "field").text == "x🦋yz");
    edit(router.replace_text(layout(), ""));
    CHECK(get(layout(), "field").text.empty());
    CHECK(get(layout(), "echo").text.empty());
    auto switched = edit(router.press(layout(), 1, 5, 27));
    CHECK(switched.size() == 2 && !switched[0].data.BoolOr() && switched[1].data.BoolOr());
    CHECK(find(layout(), "hint"));
    CHECK(get(layout(), "field").property_bag.Find("#text_edit_selected")->BoolOr(true) == false);

    services metrics;
    metrics.textWidth = [](const std::string& line, float, engine::FontKind) {
        return 6.f * static_cast<float>(line.size());
    };
    metrics.lineHeight = [](float, engine::FontKind) { return 9.f; };
    page.set_services(metrics);
    edit(router.text(layout(), "abcd"));
    CHECK(get(layout(), "book").text == "abcd");
    CHECK(get(layout(), "book_text").lines == std::vector<std::string>({"ab", "cd"}));
    edit(router.text(layout(), "e"));
    CHECK(get(layout(), "book").text == "abcd");
    edit(router.replace_text(layout(), "x\r\nyzABCDEF"));
    CHECK(get(layout(), "book").text == "x\nyz");
    auto canceled = edit(router.key(layout(), edit_key::escape));
    CHECK(canceled.size() == 1 && canceled[0].phase == input_phase::text_selection && !canceled[0].data.BoolOr());
    CHECK(router.editing().empty());

    page.set("#content", value("host"));
    CHECK(get(layout(), "field").text == "host");
    edit(router.press(layout(), 2, 5, 48));
    edit(router.text(layout(), "x"));
    CHECK(get(layout(), "no_limit").text.empty());
    edit(router.press(layout(), 3, 5, 67));
    CHECK(router.editing().empty());
    page.set_input_mode(input_mode::touch);
    edit(router.press(layout(), 4, 5, 6));
    CHECK(router.editing().empty());
    edit(router.release(layout(), 4, 5, 6));
    CHECK(router.editing().ends_with("/field"));
    page.set_services({});
    page.set_input_mode(input_mode::keyboard_mouse);
    edit(router.press(layout(), 5, 1, 6));
    edit(router.move(layout(), 5, 95, 6));
    edit(router.release(layout(), 5, 95, 6));
    CHECK(get(layout(), "field").property_bag.Find("#edit_anchor")->IntegerOr(-1) == 0);
    CHECK(get(layout(), "field").property_bag.Find("#edit_caret")->IntegerOr(-1) == 4);
    page.set_input_mode(input_mode::gamepad);
    CHECK(router.focused().ends_with("/field"));
    auto confirmed = edit(router.activate(layout()));
    CHECK(confirmed.size() == 1 && !confirmed[0].data.BoolOr());
    CHECK(router.editing().empty());
}
}

int main() try {
    value source;
    std::string error;
    CHECK(value::Parse(R"JSON({"namespace":"original",
      "gestures":{"type":"screen","controls":[{"outer@original.view":{"scrollbar_box":"outer_thumb","controls":[
        {"viewport":{"type":"panel","size":[80,100],"anchor_from":"top_left","anchor_to":"top_left","controls":[
          {"content":{"type":"panel","size":[80,600],"anchor_from":"top_left","anchor_to":"top_left",
            "controls":[{"inner@original.view":{"touch_mode":false}}]}}
        ]}},
        {"rail":{"type":"scroll_track","size":[10,100],"anchor_from":"top_right","anchor_to":"top_right","alpha":0.7}},
        {"outer_thumb":{"type":"scrollbar_box","visible":false,"size":[10,100],"anchor_from":"top_right","anchor_to":"top_right",
          "controls":[{"art":{"type":"panel","alpha":0.2,"propagate_alpha":true,"controls":[
            {"ink":{"type":"panel","alpha":0.5}}
          ]}}]}}
      ]}}]},
      "view":{"type":"scroll_view","size":[100,100],"anchor_from":"top_left","anchor_to":"top_left",
        "scroll_view_port":"viewport","scroll_content":"content","scrollbar_track":"rail","scrollbar_box":"thumb",
        "always_listen_to_input":true,"always_handle_pointer":true,"touch_mode":true,
        "scrollbar_touch_button":"button.pan","button_mappings":[{"from_button_id":"button.menu_select","to_button_id":"button.pan"}],
        "bindings":[{"binding_name":"#gesture_control_enabled"}],"controls":[
          {"viewport":{"type":"panel","size":[80,100],"anchor_from":"top_left","anchor_to":"top_left","controls":[
            {"content":{"type":"panel","size":[80,600],"anchor_from":"top_left","anchor_to":"top_left","controls":[
              {"row":{"type":"button","size":[60,60],"offset":[0,15],"anchor_from":"top_left","anchor_to":"top_left"}}
            ]}}
          ]}},
          {"rail":{"type":"scroll_track","size":[10,100],"anchor_from":"top_right","anchor_to":"top_right"}},
          {"thumb":{"type":"scrollbar_box","size":[10,100],"anchor_from":"top_right","anchor_to":"top_right"}}
        ]},
      "edits":{"type":"screen","controls":[
        {"field":{"type":"edit_box","text_box_name":"field","text_control":"entry","place_holder_control":"hint",
          "place_holder_text_hover_color":[0.25,0.5,0.75],"max_length":4,
          "size":[100,18],"focus_enabled":true,"anchor_from":"top_left","anchor_to":"top_left","controls":[
            {"entry":{"type":"label","text":"#display","size":[100,18],"localize":false,"bindings":[
              {"binding_name":"#content","binding_name_override":"#display"}
            ]}},
            {"hint":{"type":"label","text":"Type here","size":[100,18]}}
          ]}},
        {"echo":{"type":"label","text":"#text","offset":[0,90],"size":[100,12],"anchor_from":"top_left",
          "anchor_to":"top_left","bindings":[{"binding_name":"#content","binding_name_override":"#text"}]}},
        {"book":{"type":"edit_box","text_box_name":"book","text_control":"book_text","max_length":20,
          "constrain_to_rect":true,"enabled_newline":true,"size":[100,18],"offset":[0,20],
          "anchor_from":"top_left","anchor_to":"top_left","controls":[
            {"book_text":{"type":"label","size":[12,18],"anchor_from":"top_left","anchor_to":"top_left"}}
          ]}},
        {"no_limit":{"type":"edit_box","size":[100,18],"offset":[0,40],"anchor_from":"top_left","anchor_to":"top_left"}},
        {"unselectable":{"type":"edit_box","size":[100,18],"offset":[0,60],"anchor_from":"top_left","anchor_to":"top_left",
          "button_mappings":[{"from_button_id":"button.menu_select","to_button_id":"button.read",
            "handle_select":false}]}}
      ]}
    })JSON", source, error));
    context ctx;
    touch(ctx, source);
    text(ctx, source);
    std::cout << "Touch gestures and text editing checks passed\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
