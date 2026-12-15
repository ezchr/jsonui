#include "BrArchive.hpp"
#include <jsonui/assets.hpp>
#include <jsonui/detail/FileIo.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>

namespace jsonui {
namespace fs = std::filesystem;

namespace {
bool valid_name(std::string_view name) {
    return !name.empty() && name.find_first_of("\\:") == name.npos && !name.contains('\0');
}

bool valid_relative(const fs::path& relative) {
    if (relative.empty() || relative.is_absolute() || relative.has_root_name())
        return false;
    for (const auto& piece : relative)
        if (piece == ".." || piece == ".")
            return false;
    return true;
}

std::optional<fs::path> safe_file(const fs::path& root, const fs::path& relative) {
    if (!valid_relative(relative))
        return {};
    std::error_code error;
    const auto base = fs::weakly_canonical(root, error);
    if (error)
        return {};
    const auto path = fs::weakly_canonical(root / relative, error);
    if (error || !fs::is_regular_file(path, error))
        return {};
    const auto within = path.lexically_relative(base);
    if (within.empty() || *within.begin() == "..")
        return {};
    return path;
}

std::pair<int, int> image_size(std::string_view header, const fs::path& name) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(header.data());
    if (header.size() >= 24 && bytes[0] == 137 && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G' &&
        bytes[12] == 'I' && bytes[13] == 'H' && bytes[14] == 'D' && bytes[15] == 'R') {
        auto be32 = [&](int offset) {
            return (uint32_t(bytes[offset]) << 24) | (uint32_t(bytes[offset + 1]) << 16) |
                   (uint32_t(bytes[offset + 2]) << 8) | bytes[offset + 3];
        };
        auto w = be32(16), h = be32(20);
        if (w && h && w <= 16384 && h <= 16384)
            return {int(w), int(h)};
    }
    if (header.size() >= 18 && name.extension() == ".tga") {
        const int w = bytes[12] | bytes[13] << 8, h = bytes[14] | bytes[15] << 8;
        if (w && h && w <= 16384 && h <= 16384)
            return {w, h};
    }
    return {};
}
}

assets::assets(std::vector<fs::path> roots, texture_mounts texture_roots)
    : roots_(std::move(roots)), texture_roots_(std::move(texture_roots)) {
}

std::optional<fs::path> assets::resolve(std::string_view name) const {
    if (!valid_name(name))
        return {};
    for (const auto& root : roots_)
        if (auto path = safe_file(root, fs::path(name)))
            return path;
    return {};
}

bool assets::read_archived(const fs::path& root, const fs::path& relative, std::string& out) const {
    if (!relative.has_parent_path() || !valid_relative(relative))
        return false;
    auto archive_name = fs::path("__brarchive") / relative.parent_path();
    archive_name += ".brarchive";
    const auto path = safe_file(root, archive_name);
    if (!path)
        return false;
    const auto key = path->string();
    auto cached = archives_.find(key);
    if (cached == archives_.end()) {
        std::shared_ptr<const engine::BrArchive> opened;
        if (auto archive = engine::BrArchive::Open(*path))
            opened = std::make_shared<const engine::BrArchive>(std::move(*archive));
        if (archives_.size() >= 64)
            archives_.clear();
        cached = archives_.emplace(key, std::move(opened)).first;
    }
    const auto& archive = cached->second;
    if (!archive)
        return false;
    const auto member = archive->Entries().find(relative.filename().string());
    return member != archive->Entries().end() && archive->Read(member->second, out);
}

const std::vector<fs::path>& assets::roots_for(std::string_view file_system) const {
    if (file_system == default_texture_file_system)
        return roots_;
    static const std::vector<fs::path> unmounted;
    constexpr std::array<std::string_view, 11> providers{
        "InAppPackage", "RawPath",   "RawPersistent", "InSettingDir", "InExternalDir", "InServerPackage",
        "InDataDir",    "InUserDir", "InWorldDir",    "StoreCache",   "MaterialsDir",
    };
    if (std::ranges::find(providers, file_system) == providers.end())
        return unmounted;
    const auto it = texture_roots_.find(std::string(file_system));
    return it != texture_roots_.end() ? it->second : unmounted;
}

std::optional<std::string> assets::read(std::string_view name, std::string_view file_system) const {
    if (!valid_name(name))
        return {};
    const fs::path relative(name);
    std::string content;
    for (const auto& root : roots_for(file_system)) {
        if (const auto path = safe_file(root, relative)) {
            if (file::Read(*path, content))
                return content;
        } else if (read_archived(root, relative, content))
            return content;
    }
    return {};
}

const json::Value& assets::texture_compatibility() const {
    if (!compatibility_textures_) {
        constexpr auto mapping = "texture_backwards_compatibility_mapping.json";
        const auto load = [&](const fs::path& root) {
            std::string bytes, error;
            json::Value parsed;
            const auto path = safe_file(root, mapping);
            if (!path || !file::Read(*path, bytes) || !json::Value::Parse(bytes, parsed, error) ||
                !parsed.IsObject())
                return false;
            compatibility_textures_ = std::move(parsed);
            return true;
        };
        for (const auto& root : roots_) {
            if (load(root))
                break;
            auto pack = root.lexically_normal();
            if (!pack.has_filename())
                pack = pack.parent_path();
            const auto parent = pack.parent_path();
            if (parent.filename() == "resource_packs" && load(parent.parent_path()))
                break;
        }
        if (!compatibility_textures_)
            compatibility_textures_.emplace();
    }
    return *compatibility_textures_;
}

std::optional<texture_asset> assets::texture(std::string_view ref, std::string_view file_system) const {
    if (!valid_name(ref) || file_system.contains('\0'))
        return {};
    std::string key(file_system);
    key.push_back('\0');
    key.append(ref);
    if (auto it = textures_.find(key); it != textures_.end())
        return it->second;
    std::optional<texture_asset> result;
    fs::path name(ref);
    if (valid_relative(name)) {
        auto alias = name;
        alias.replace_extension();
        const auto* entry = file_system == default_texture_file_system
                                ? texture_compatibility().Find(alias.generic_string())
                                : nullptr;
        const auto* legacy = entry ? entry->Find("back_compat_texture") : nullptr;
        const auto find = [&](const fs::path& root, const fs::path& relative) {
            if (const auto path = safe_file(root, relative)) {
                std::ifstream in(*path, std::ios::binary);
                std::array<char, 24> header;
                in.read(header.data(), header.size());
                auto [w, h] = image_size({header.data(), static_cast<size_t>(in.gcount())}, relative);
                result = texture_asset{*path, w, h, {}, relative.generic_string()};
            } else {
                std::string bytes;
                if (!read_archived(root, relative, bytes))
                    return false;
                auto [w, h] = image_size(bytes, relative);
                result = texture_asset{{}, w, h, {}, relative.generic_string()};
            }
            return true;
        };
        const auto find_texture = [&](const fs::path& root, const fs::path& path) {
            if (path.has_extension())
                return find(root, path);
            const auto location = path.generic_string();
            return find(root, location + ".png") || find(root, location + ".tga");
        };
        for (const auto& root : roots_for(file_system)) {
            // A legacy replacement must come from a pack ahead of the modern texture.
            if (find_texture(root, name))
                break;
            if (legacy && legacy->IsString() && valid_name(legacy->string) &&
                find_texture(root, legacy->string)) {
                const auto read_pair = [&](const char* property) -> std::array<float, 2> {
                    const auto* pair = entry->Find(property);
                    if (!pair || !pair->IsArray() || pair->array.size() < 2)
                        return {};
                    return {static_cast<float>(std::max(0.0, pair->array[0].NumberOr(0))),
                            static_cast<float>(std::max(0.0, pair->array[1].NumberOr(0)))};
                };
                result->default_uv = read_pair("uv");
                result->default_uv_size = read_pair("uv_size");
                break;
            }
        }
    }
    if (result) {
        name.replace_extension(".json");
        if (const auto sidecar = read(name.generic_string(), file_system)) {
            std::string error;
            json::Value value;
            if (json::Value::Parse(*sidecar, value, error))
                result->metadata = engine::ParseTextureSidecar(value);
        }
    }
    if (textures_.size() >= 8192)
        textures_.clear();
    textures_.emplace(key, result);
    return result;
}

void assets::load_language(std::string_view locale) {
    translations_.clear();
    auto load = [&](const fs::path& root, std::string_view lang) {
        const auto relative = fs::path("texts") / (std::string(lang) + ".lang");
        const auto path = safe_file(root, relative);
        std::string text;
        if (path ? !file::Read(*path, text) : !read_archived(root, relative, text))
            return;
        std::string_view source(text);
        if (source.starts_with("\xef\xbb\xbf"))
            source.remove_prefix(3);
        while (!source.empty()) {
            const auto end = source.find('\n');
            auto line = source.substr(0, end);
            if (end == std::string_view::npos)
                source = {};
            else
                source.remove_prefix(end + 1);
            if (line.ends_with('\r'))
                line.remove_suffix(1);
            if (line.empty() || line.starts_with('#'))
                continue;
            const auto eq = line.find('=');
            if (eq == std::string_view::npos)
                continue;
            auto value = line.substr(eq + 1);
            if (auto comment = value.find("\t#"); comment != std::string_view::npos)
                value = value.substr(0, comment);
            if (translations_.size() < 131072 || translations_.contains(std::string(line.substr(0, eq))))
                translations_.insert_or_assign(std::string(line.substr(0, eq)), std::string(value));
        }
    };
    if (locale.empty() || locale.size() > 32 ||
        !std::all_of(locale.begin(), locale.end(), [](unsigned char c) {
            return std::isalnum(c) || c == '_' || c == '-';
        }))
        locale = "en_US";
    for (auto it = roots_.rbegin(); it != roots_.rend(); ++it)
        load(*it, "en_US");
    if (locale != "en_US")
        for (auto it = roots_.rbegin(); it != roots_.rend(); ++it)
            load(*it, locale);
}

std::string assets::localize(std::string_view key) const {
    if (auto it = translations_.find(std::string(key)); it != translations_.end())
        return it->second;
    return std::string(key);
}

void assets::invalidate() {
    textures_.clear();
    archives_.clear();
    compatibility_textures_.reset();
}
}
