#pragma once
#include <string>
#include <string_view>

namespace jsonui::engine::reference {
inline constexpr std::string_view packedTexturePrefix = "__jsonui_packed_texture_";
std::string SplitName(const std::string& key, std::string* ref = nullptr);
}
