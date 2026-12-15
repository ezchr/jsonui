#include <jsonui/localization.hpp>

#include <algorithm>
#include <vector>

namespace jsonui {
namespace {

constexpr std::size_t max_text_bytes = 8192;

constexpr bool is_conversion(char c) noexcept {
    return c == 's' || c == 'd';
}

}

std::string format_localized(std::string_view raw, std::span<const std::string> arguments,
                             const std::function<std::string(std::string_view)>& lookup) {
    if (arguments.empty())
        return std::string(raw);
    std::vector<std::string> args;
    args.reserve(arguments.size());
    for (const auto& argument : arguments) {
        std::string text = argument;
        if (lookup && text.starts_with('%'))
            text = lookup(std::string_view(text).substr(1));
        if (text.size() > max_text_bytes)
            text.resize(max_text_bytes);
        args.push_back(std::move(text));
    }

    std::string output;
    output.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '$' && i + 1 < raw.size() && is_conversion(raw[i + 1])) {
            ++i;
            continue;
        }
        output += raw[i];
    }

    const auto replace = [&](std::size_t at, std::string_view argument) {
        const auto take = std::min(argument.size(), max_text_bytes - std::min(at, max_text_bytes));
        output.replace(at, 2, argument.substr(0, take));
        if (output.size() > max_text_bytes)
            output.resize(max_text_bytes);
        return take;
    };

    std::size_t next = 0;
    for (std::size_t pos = 0; (pos = output.find('%', pos)) != std::string::npos;) {
        if (pos + 1 == output.size() || !is_conversion(output[pos + 1])) {
            ++pos;
            continue;
        }
        replace(pos, next < args.size() ? std::string_view(args[next]) : std::string_view{});
        ++next;
        if (pos && output[pos - 1] == '%')
            --pos;
    }
    for (std::size_t pos = 0; (pos = output.find('%', pos)) != std::string::npos;) {
        if (pos + 1 == output.size() || output[pos + 1] < '0' || output[pos + 1] > '9') {
            ++pos;
            continue;
        }
        const auto index = next + static_cast<std::size_t>(output[pos + 1] - '0');
        if (index && index <= args.size())
            pos += replace(pos, args[index - 1]);
        else
            pos += 2;
    }
    return output;
}

}
