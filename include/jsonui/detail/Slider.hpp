#pragma once

#include <algorithm>
#include <cmath>
#include <jsonui/value.hpp>

namespace jsonui::detail {

inline double slider_steps(const json::Value& properties, const json::Value& bag) noexcept {
    const auto* steps = bag.Find("#slider_steps");
    if (!steps || !steps->IsNumber())
        steps = properties.Find("slider_steps");
    if (!steps || !steps->IsNumber() || !std::isfinite(steps->NumberOr()))
        return 1;
    return std::clamp(std::floor(steps->NumberOr()), 1., 1000000.);
}

inline double slider_value(const json::Value& bag) noexcept {
    const auto* number = bag.Find("#slider_value");
    return number && number->IsNumber() && std::isfinite(number->NumberOr()) ? number->NumberOr() : 0.;
}

inline double slider_fraction(double number, double steps) noexcept {
    return std::clamp(steps > 1 ? number / (steps - 1) : number, 0., 1.);
}

inline double slider_from_fraction(double fraction, double steps) noexcept {
    fraction = std::clamp(fraction, 0., 1.);
    return steps > 1 ? std::round(fraction * (steps - 1)) : fraction;
}

}
