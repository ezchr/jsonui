#pragma once

#include <functional>
#include <span>
#include <string>
#include <string_view>

namespace jsonui {

// Fills a localized string's format slots the way the game does: "$s"/"$d" suffixes of positional
// markers are dropped, then each "%s"/"%d" takes the next argument in order and each "%N" takes
// argument N counted after those. An argument starting with '%' is itself a string-table key.
// Missing arguments become empty text.
std::string format_localized(std::string_view pattern, std::span<const std::string> arguments,
                             const std::function<std::string(std::string_view)>& lookup = {});

}
