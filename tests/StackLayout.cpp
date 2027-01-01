#include <jsonui/jsonui.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace jsonui;

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            std::cerr << "line " << __LINE__ << ": " #condition "\n";                                        \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

namespace {
const rect& bounds(const frame& scene, std::string_view name) {
    const auto it = std::ranges::find(scene.controls, name, &control::id);
    if (it == scene.controls.end())
        throw std::runtime_error("missing control: " + std::string(name));
    return it->bounds;
}

bool near(float a, float b) {
    return std::abs(a - b) < 0.01f;
}
}

int main() {
    context ctx;
    value document;
    std::string error;
    value header;
    CHECK(value::Parse(R"({
        "namespace":"toolbar",
        "page":{"type":"stack_panel","orientation":"horizontal","controls":[
          {"title":{"type":"panel","size":["fill",20]}},
          {"actions":{"type":"stack_panel","orientation":"horizontal",
           "factory":{"name":"items","control_name":"toolbar.action"},
           "bindings":[{"binding_name":"#count","binding_name_override":"#collection_length"}]}},
          {"close":{"type":"panel","size":[20,20]}}]},
        "action":{"type":"panel","size":[16,20]}
    })", header, error));
    auto bar = ctx.create_document(header, "toolbar.page");
    for (int count : {0, 2, 0}) {
        bar.set("#count", value(count));
        const auto& layout = bar.layout({320, 20});
        CHECK(near(bounds(layout, "actions").width, count * 16));
        CHECK(near(bounds(layout, "title").width, 300 - count * 16));
        CHECK(near(bounds(layout, "close").x, 300));
    }
    // A chest form: the background is as high as the stack inside it, and the grid of slots and
    // one block of that stack have the height "default".
    CHECK(value::Parse(R"json({
        "namespace":"chest",
        "slot":{"type":"image","size":[18,18],"texture":"textures/probe"},
        "row":{"type":"stack_panel","orientation":"horizontal","size":["default",18],"controls":[
            {"slot_a":{"type":"image","size":[18,18],"texture":"textures/probe"}},
            {"slot_b":{"type":"image","size":[18,18],"texture":"textures/probe"}}]},
        "page":{"type":"panel","size":["100%","100%"],"controls":[{"background":{"type":"image",
            "texture":"textures/probe","size":["100%c + 14px","100%c + 11px"],"controls":[{"container":{
            "type":"panel","size":["100%c","100%c"],"controls":[{"stack":{"type":"stack_panel",
                "orientation":"vertical","size":["36px","100%c"],"controls":[
                {"chest":{"type":"grid","size":["100%","default"],"grid_dimensions":[2,5],
                    "grid_item_template":"chest.slot"}},
                {"inventory":{"type":"stack_panel","orientation":"vertical","size":["100%","default"],"controls":[
                    {"first@chest.row":{}},{"second@chest.row":{}},{"third@chest.row":{}}]}},
                {"gap":{"type":"panel","size":[0,3]}},
                {"hotbar@chest.row":{}}]}}]}}]}}]}
    })json",
                       document, error));
    auto page = ctx.create_document(document, "chest.page");
    const auto& scene = page.layout({320, 240});
    const auto& background = bounds(scene, "background");
    const auto& chest = bounds(scene, "chest");
    const auto& inventory = bounds(scene, "inventory");
    const auto& hotbar = bounds(scene, "hotbar");
    CHECK(near(chest.height, 5 * 18));
    CHECK(near(inventory.height, 3 * 18));
    CHECK(near(background.height, 90 + 3 * 18 + 3 + 18 + 11));
    CHECK(near(inventory.y, chest.y + 90));
    CHECK(near(hotbar.y, inventory.y + 3 * 18 + 3));
    CHECK(near(hotbar.width, 2 * 18));
    CHECK(hotbar.y + hotbar.height <= background.y + background.height);
}
