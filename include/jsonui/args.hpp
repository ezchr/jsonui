#pragma once

#include <concepts>
#include <cstddef>
#include <jsonui/value.hpp>
#include <string_view>
#include <type_traits>
#include <utility>

namespace jsonui {
using value = json::Value;
enum class ui_profile { classic, pocket };
enum class input_mode { none, keyboard_mouse, touch, gamepad, gamepad_and_mouse, motion_controller };

template <std::size_t N> struct fixed_string {
    char text[N]{};

    constexpr fixed_string(const char (&source)[N]) {
        for (std::size_t i = 0; i < N; ++i)
            text[i] = source[i];
    }

    constexpr std::string_view view() const {
        return {text, N - 1};
    }

    constexpr bool contains(char c) const {
        for (std::size_t i = 0; i + 1 < N; ++i)
            if (text[i] == c)
                return true;
        return false;
    }

    constexpr bool starts_with(char c) const {
        return N > 1 && text[0] == c;
    }
};

template <class T> struct value_traits;

template <class T> value to_value(T&& input) {
    using U = std::remove_cvref_t<T>;
    if constexpr (std::same_as<U, value>)
        return std::forward<T>(input);
    else if constexpr (std::same_as<U, bool>)
        return value(input);
    else if constexpr (std::is_integral_v<U>)
        return value(input);
    else if constexpr (std::is_arithmetic_v<U>)
        return value(static_cast<double>(input));
    else if constexpr (std::same_as<U, std::nullptr_t>)
        return value{};
    else if constexpr (std::is_convertible_v<T, std::string_view>)
        return value(std::string(std::string_view(input)));
    else
        return value_traits<U>::convert(std::forward<T>(input));
}

struct named_arg {
    std::string name;
    value data;
};

template <fixed_string Name, class T> named_arg arg(T&& input) {
    static_assert(Name.starts_with('#'), "Binding names start with #");
    return {std::string(Name.view()), to_value(std::forward<T>(input))};
}

template <class T> named_arg arg(std::string_view name, T&& input) {
    return {std::string(name), to_value(std::forward<T>(input))};
}
}
