#pragma once

#include <array>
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
namespace engine {
class BrArchive;
}

using texture_mounts = std::unordered_map<std::string, std::vector<std::filesystem::path>>;
inline constexpr std::string_view default_texture_file_system = "InUserPackage";

inline std::string_view texture_file_system(const json::Value& properties) {
    const auto* system = properties.Find("texture_file_system");
    return system && system->IsString() ? std::string_view(system->StringOrEmpty()) : default_texture_file_system;
}

struct texture_asset {
    // Archive members use resource_path with assets::read to obtain the encoded bytes.
    std::filesystem::path path;
    int width = 0;
    int height = 0;
    engine::TextureSidecar metadata;
    std::string resource_path;
    std::array<float, 2> default_uv{}, default_uv_size{};
};

class assets {
  public:
    explicit assets(std::vector<std::filesystem::path> roots = {}, texture_mounts texture_roots = {});
    std::optional<std::filesystem::path> resolve(std::string_view path) const;
    std::optional<std::string> read(std::string_view path,
                                    std::string_view file_system = default_texture_file_system) const;
    std::optional<texture_asset> texture(std::string_view reference,
                                         std::string_view file_system = default_texture_file_system) const;
    std::shared_ptr<const image> pixels(std::string_view reference,
                                       std::string_view file_system = default_texture_file_system) const;
    const std::vector<std::filesystem::path>& roots() const noexcept { return roots_; }
    void load_language(std::string_view locale);
    std::string localize(std::string_view key) const;
    void invalidate();

  private:
    const json::Value& texture_compatibility() const;
    const std::vector<std::filesystem::path>& roots_for(std::string_view file_system) const;
    bool read_archived(const std::filesystem::path& root, const std::filesystem::path& relative,
                       std::string& out) const;
    std::vector<std::filesystem::path> roots_;
    texture_mounts texture_roots_;
    std::unordered_map<std::string, std::string> translations_;
    mutable std::unordered_map<std::string, std::optional<texture_asset>> textures_;
    mutable std::unordered_map<std::string, std::shared_ptr<const image>> pixels_;
    mutable std::optional<json::Value> compatibility_textures_;
    mutable std::unordered_map<std::string, std::shared_ptr<const engine::BrArchive>> archives_;
};
}
