#pragma once

#include <filesystem>
#include <jsonui/detail/UiTextureMeta.hpp>
#include <jsonui/image.hpp>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace jsonui {
struct texture_asset {
    std::filesystem::path path;
    int width = 0;
    int height = 0;
    engine::TextureSidecar metadata;
};

class assets {
  public:
    explicit assets(std::vector<std::filesystem::path> roots = {});
    std::optional<std::filesystem::path> resolve(std::string_view path) const;
    std::optional<texture_asset> texture(std::string_view reference) const;
    // Decoded pixels for a texture reference (cached; null when missing or undecodable).
    std::shared_ptr<const image> pixels(std::string_view reference) const;

    const std::vector<std::filesystem::path>& roots() const noexcept {
        return roots_;
    }

    void load_language(std::string_view locale);
    std::string localize(std::string_view key) const;
    void invalidate();

  private:
    std::vector<std::filesystem::path> roots_;
    std::unordered_map<std::string, std::string> translations_;
    mutable std::unordered_map<std::string, std::optional<texture_asset>> textures_;
    mutable std::unordered_map<std::string, std::shared_ptr<const image>> pixels_;
};
}
