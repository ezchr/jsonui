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

}

int main() {
    context ctx;
    value document;
    std::string error;
    CHECK(value::Parse(R"JSON({"namespace":"widgets",
      "book":{"type":"scroll_view","scroll_speed":10,"scroll_content":"paper",
          "scrollbar_box":"thumb","scrollbar_track":"track","controls":[
          {"paper":{"type":"button","anchor_from":"top_left","anchor_to":"top_left","size":[80,300]}},
          {"track":{"type":"scroll_track","size":[10,100],"anchor_from":"top_right","anchor_to":"top_right"}},
          {"thumb":{"type":"scrollbar_box","size":[10,20],"anchor_from":"top_right","anchor_to":"top_right"}}]},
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
        ]}}]}
    })JSON",
                       document, error));
    for (bool page : {true, false}) {
        auto book = ctx.create_document(document, "widgets.book");
        input_router input;
        input.page_scroll_tracks = page;
        const auto layout = [&]() -> const frame& {
            return book.layout({100, 100});
        };
        const auto y = [&] {
            return get(layout(), "book").scroll_offset;
        };
        const auto& start = layout();
        CHECK(get(start, "book").scroll_thumb_index < start.controls.size());
        book.apply_input(input.wheel(start, 15, 10, -2));
        book.apply_input(input.wheel(start, 15, 10, -2));
        CHECK(y() == 40 && get(layout(), "paper").bounds.y == -40);
        book.apply_input(input.press(layout(), 2, 95, 80));
        book.apply_input(input.release(layout(), 2, 95, 80));
        CHECK(y() == (page ? 140 : 160));
        const float old = y();
        const float grab = get(layout(), "thumb").bounds.y + 4;
        book.apply_input(input.press(layout(), 3, 95, grab));
        book.apply_input(input.move(layout(), 3, 75, grab - 16));
        book.apply_input(input.release(layout(), 3, 75, grab - 16));
        CHECK(y() == old - 40 && close(get(layout(), "thumb").bounds.y, y() * .4f));
    }
    auto scroll = ctx.create_document(document, "widgets.scroll");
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
    CHECK(close(get(scroll.layout({120, 120}), "scroller").scroll_offset, 50));
    scroll.apply_input(scroll_router.move(scroll.layout({120, 120}), 2, 100, 90));
    CHECK(close(get(scroll.layout({120, 120}), "scroller").scroll_offset, 50));
    scroll.apply_input(scroll_router.release(scroll.layout({120, 120}), 2, 100, 90));
    scroll.apply_input(scroll_router.wheel(scroll.layout({120, 120}), 10, 10, -2));
    CHECK(close(get(scroll.layout({120, 120}), "scroller").scroll_offset, 82));

    auto horizontal = ctx.create_document(document, "widgets.horizontal_scroll");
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
    CHECK(close(get(horizontal.layout({120, 120}), "scroller").scroll_offset, 70.f + 17.f * 920.f / 76.f));
    horizontal.apply_input(horizontal_router.move(horizontal.layout({120, 120}), 3, 110, 110));
    const auto& right = horizontal.layout({120, 120});
    CHECK(close(get(right, "scroller").scroll_offset, 920));
    CHECK(close(get(right, "thumb").bounds.x, 81));
    horizontal.apply_input(horizontal_router.release(right, 3, 110, 110));
    horizontal.apply_input(horizontal_router.press(horizontal.layout({120, 120}), 4, 22, 95));
    CHECK(close(get(horizontal.layout({120, 120}), "scroller").scroll_offset, 840));
    horizontal.apply_input(horizontal_router.release(horizontal.layout({120, 120}), 4, 22, 95));
    horizontal.apply_input(horizontal_router.press(horizontal.layout({120, 120}), 4, 5, 95));
    CHECK(close(get(horizontal.layout({120, 120}), "scroller").scroll_offset, 760));
    horizontal.apply_input(horizontal_router.release(horizontal.layout({120, 120}), 4, 5, 95));
    horizontal.apply_input(horizontal_router.scroll(horizontal.layout({120, 120}), 15, 10, -920, 0));
    horizontal.apply_input(horizontal_router.scroll(horizontal.layout({120, 120}), 15, 10, .1f, 0.f));
    const auto& substep = horizontal.layout({120, 120});
    CHECK(close(get(substep, "scroller").scroll_offset, .1));
    CHECK(close(get(substep, "columns").bounds.x, 5));
    horizontal.apply_input(horizontal_router.scroll(substep, 15, 10, .1f, 0.f));
    const auto& nextStep = horizontal.layout({120, 120});
    CHECK(close(get(nextStep, "scroller").scroll_offset, .2));
    CHECK(close(get(nextStep, "columns").bounds.x, 4.875));
    auto touchColumns = ctx.create_document(document, "widgets.horizontal_scroll");
    touchColumns.set_input_mode(input_mode::touch);
    input_router touchRouter;
    const auto view = [&]() -> const frame& { return touchColumns.layout({120, 120}); };
    touchColumns.apply_input(touchRouter.press(view(), 5, 15, 15));
    CHECK(touchRouter.move(view(), 5, 15, 10).empty());
    // Changing the binding while held gates movement without losing the capture.
    const std::string path = get(view(), "scroller").path;
    touchColumns.set_control_property(path, "#gesture_control_enabled", value(false));
    CHECK(touchRouter.move(view(), 5, 5, 10).empty());
    touchColumns.set_control_property(path, "#gesture_control_enabled", value(true));
    touchColumns.apply_input(touchRouter.move(view(), 5, -5, 10));
    touchColumns.update(.05);
    CHECK(std::abs(get(view(), "scroller").scroll_offset - 12.4924f) < .001f);
    CHECK(close(get(view(), "columns").bounds.y, 5));
    touchColumns.set_control_property(path, "#force_scroll_to_end", value(true));
    CHECK(close(get(view(), "scroller").scroll_offset, 920));
    touchColumns.apply_input(touchRouter.move(view(), 5, 5, 10));
    touchColumns.update(.05);
    CHECK(std::abs(get(view(), "scroller").scroll_offset - (920.f - 12.4924f)) < .001f);
    const auto touchRelease = touchRouter.release(view(), 5, 5, 10);
    CHECK(std::ranges::none_of(touchRelease, [](const auto& event) {
        return event.phase == input_phase::activate;
    }));
    touchColumns.apply_input(touchRelease);
    std::cout << "Scroll layout and track drag checks passed\n";
}
