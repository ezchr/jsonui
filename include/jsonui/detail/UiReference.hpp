#pragma once
#include <string>
#include <string_view>

namespace jsonui::engine::reference {
inline constexpr std::string_view packedTexturePrefix = "texture:";

std::string SplitName(const std::string& key, std::string* ref = nullptr);
}
