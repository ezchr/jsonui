// Lines of bitmap text are 10 units high, each with its 8 unit glyph cell in the middle.
#include <jsonui/jsonui.hpp>
#include <jsonui/text.hpp>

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
const control& named(const frame& scene, std::string_view name) {
    const auto it = std::ranges::find(scene.controls, name, &control::id);
    if (it == scene.controls.end())
        throw std::runtime_error("missing control: " + std::string(name));
    return *it;
}

bool near(float a, float b) {
    return std::abs(a - b) < 0.01f;
}
}

int main() {
    context ctx;
    value document;
    std::string error;
    CHECK(value::Parse(R"json({
        "namespace":"lines",
        "page":{"type":"panel","size":[100,60],"controls":[
            {"stack":{"type":"stack_panel","orientation":"vertical","size":["100%","100%c"],
                "anchor_from":"top_left","anchor_to":"top_left","controls":[
                {"two":{"type":"label","size":["100%","default"],"text":"one\ntwo"}},
                {"after":{"type":"panel","size":["100%",2]}},
                {"tight":{"type":"label","size":["100%",18],"text":"one\ntwo"}}]}}]}
    })json",
                       document, error));
    auto page = ctx.create_document(document, "lines.page");
    const auto& scene = page.layout({320, 240});
    const auto& two = named(scene, "two");
    CHECK(near(two.bounds.height, 20));
    CHECK(near(named(scene, "after").bounds.y, two.bounds.y + 20));
    // The last line needs room for its glyph cell only.
    CHECK(named(scene, "tight").lines.size() == 2);

    text_style style;
    const auto text = ctx.fonts()->layout("a\na", style);
    CHECK(text.quads.size() == 2);
    CHECK(near(text.height, 20));
    CHECK(near(text.quads[0].dst.y, 1));
    CHECK(near(text.quads[1].dst.y, 11));
}
