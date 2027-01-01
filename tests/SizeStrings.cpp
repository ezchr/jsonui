// Size and offset strings are read as the game reads them.
#include "jsonui/detail/layout/Dimensions.hpp"

#include <cmath>
#include <iostream>

using namespace jsonui::engine::layout;

namespace {
float value(const char* text) {
    DimContext c;
    c.parent = 200;
    c.childrenMax = 30;
    c.fill = 50;
    c.defaultValue = 0;
    float out = -1000;
    EvalDim(ParseDim(jsonui::json::Value(text)), c, out);
    return out;
}
}

int main() {
    const struct {
        const char* text;
        float want;
    } cases[] = {
        {"100% - 4px", 196}, {"100% - 4", 200}, {"50 % + 2 px", 102}, {"default-4px", -4},
        {"100% - fill", 200}, {"fill", 50},     {"10", 10},           {"0%cm + 5px", 5},
        {"100%cm", 30},
    };
    int bad = 0;
    for (const auto& t : cases)
        if (std::abs(value(t.text) - t.want) > 0.01f) {
            std::cerr << t.text << ": " << value(t.text) << ", want " << t.want << "\n";
            ++bad;
        }
    return bad ? 1 : 0;
}
