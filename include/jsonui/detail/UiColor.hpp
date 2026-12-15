#pragma once

#include "jsonui/value.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace jsonui::engine {

inline const json::Value& WhiteUiColor() {
    static const auto white = [] {
        auto color = json::Value::MakeArray();
        color.As<json::Value::Array>().assign(4, json::Value(1));
        return color;
    }();
    return white;
}

inline json::Value ReadUiColor(const json::Value& input, const json::Value& fallback = WhiteUiColor(),
                               bool preserveRgb = false) {
    if (input.IsArray()) {
        if ((input.ArrayOrEmpty().size() == 4 || (preserveRgb && input.ArrayOrEmpty().size() == 3)) &&
            std::ranges::all_of(input.ArrayOrEmpty(), &json::Value::IsNumber))
            return input;
        auto color = json::Value::MakeArray();
        for (std::size_t channel = 0; channel < 4; ++channel) {
            if (channel >= input.ArrayOrEmpty().size()) {
                color.Push(json::Value(1));
            } else {
                const auto& component = input.ArrayOrEmpty()[channel];
                color.Push(component.IsNumber() ? component : json::Value(component.BoolOr(false) ? 1 : 0));
            }
        }
        return color;
    }
    if (!input.IsString())
        return fallback;
    using RGB = std::array<float, 3>;
    using NamedColor = std::pair<std::string_view, RGB>;
    constexpr NamedColor colors[] = {
        {"black", {0, 0, 0}},         {"blue", {0, 0, 1}},         {"cyan", {0, 1, 1}},
        {"gray", {.5f, .5f, .5f}},    {"green", {0, 1, 0}},        {"grey", {.5f, .5f, .5f}},
        {"orange", {.85f, .5f, .2f}}, {"purple", {.4f, .2f, .6f}}, {"red", {1, 0, 0}},
        {"yellow", {1, 1, 0}},
    };
    auto color = json::Value::MakeArray();
    const auto match = std::ranges::find(colors, input.StringOrEmpty(), &NamedColor::first);
    const bool transparent = input.StringOrEmpty() == "nil";
    const float defaultChannel = transparent ? 0.f : 1.f;
    const auto rgb =
        match != std::end(colors) ? match->second : RGB{defaultChannel, defaultChannel, defaultChannel};
    for (float channel : rgb)
        color.Push(json::Value(static_cast<double>(channel)));
    color.Push(json::Value(transparent ? 0 : 1));
    return color;
}

}
