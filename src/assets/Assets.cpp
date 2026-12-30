#include "BrArchive.hpp"
#include <jsonui/assets.hpp>
#include <jsonui/detail/FileIo.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <memory>
#include <mutex>
#include <unordered_map>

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

std::string fold_ascii(std::string text) {
    for (auto& c : text)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c + ('a' - 'A'));
    return text;
}

// Folded directory listings for the case-insensitive fallback: a missing name is looked up
// once per directory instead of listing the directory on every miss (sidecar and .tga probes
// miss often, and texture folders can hold thousands of files). Cleared by assets::invalidate.
struct folded_listing {
    std::unordered_map<std::string, fs::path> names; // folded name -> path (empty: ambiguous)
};
std::mutex listings_mutex;
std::unordered_map<std::string, std::shared_ptr<const folded_listing>> listings;

std::shared_ptr<const folded_listing> listing(const fs::path& dir) {
    const auto key = dir.generic_string();
    {
        std::lock_guard lock(listings_mutex);
        if (auto it = listings.find(key); it != listings.end())
            return it->second;
    }
    auto out = std::make_shared<folded_listing>();
    std::error_code error;
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, error), end;
         !error && it != end; it.increment(error)) {
        auto [slot, added] = out->names.try_emplace(fold_ascii(it->path().filename().string()), it->path());
        if (!added)
            slot->second.clear(); // two names differ only by case: pick neither
    }
    std::lock_guard lock(listings_mutex);
    if (listings.size() >= 4096)
        listings.clear();
    listings.insert_or_assign(key, out);
    return out;
}

std::optional<fs::path> safe_file(const fs::path& root, const fs::path& relative) {
    if (!valid_relative(relative))
        return {};
    std::error_code error;
    fs::path base;
    {
        // A root's canonical form, once (each lookup asked the file system again).
        static std::mutex bases_mutex;
        static std::unordered_map<std::string, fs::path> bases;
        std::lock_guard lock(bases_mutex);
        auto& b = bases[root.generic_string()];
        if (b.empty())
            b = fs::weakly_canonical(root, error);
        if (error)
            return {};
        base = b;
    }
    auto candidate = root / relative;
    if (!fs::is_regular_file(candidate, error)) {
        // Some vanilla references use Windows-style case-insensitive file names.
        // Do not pick arbitrarily if two files differ only by case.
        candidate = base;
        for (const auto& piece : relative) {
            const auto exact = candidate / piece;
            error.clear();
            if (fs::exists(exact, error)) {
                candidate = exact;
                continue;
            }
            error.clear();
            const auto found = listing(candidate);
            const auto it = found->names.find(fold_ascii(piece.string()));
            if (it == found->names.end() || it->second.empty())
                return {};
            std::optional<fs::path> match = it->second;
            candidate = *match;
        }
    }
    error.clear();
    const auto path = fs::weakly_canonical(candidate, error);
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
    if (header.size() >= 18 && fold_ascii(name.extension().string()) == ".tga") {
        const int w = bytes[12] | bytes[13] << 8, h = bytes[14] | bytes[15] << 8;
        if (w && h && w <= 16384 && h <= 16384)
            return {w, h};
    }
    if (header.size() >= 4 && bytes[0] == 0xFF && bytes[1] == 0xD8) {
        // JPEG: the segments up to the frame header (SOF0..SOF15 without DHT, JPG and DAC).
        for (size_t at = 2; at + 9 <= header.size() && bytes[at] == 0xFF;) {
            const int marker = bytes[at + 1];
            if (marker == 0xFF) {
                ++at;
                continue;
            }
            if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
                const int h = bytes[at + 5] << 8 | bytes[at + 6], w = bytes[at + 7] << 8 | bytes[at + 8];
                if (w && h && w <= 16384 && h <= 16384)
                    return {w, h};
                break;
            }
            at += 2 + (size_t(bytes[at + 2]) << 8 | bytes[at + 3]);
        }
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
                // A JPEG's size stands after its other segments (previews, profiles).
                const bool jpeg = fold_ascii(path->extension().string()).starts_with(".jp");
                std::string header(jpeg ? 256 * 1024 : 24, '\0');
                in.read(header.data(), static_cast<std::streamsize>(header.size()));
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
            return find(root, location + ".png") || find(root, location + ".tga") ||
                   find(root, location + ".jpg") || find(root, location + ".jpeg");
        };
        for (const auto& root : roots_for(file_system)) {
            // A legacy replacement must come from a pack ahead of the modern texture.
            if (find_texture(root, name))
                break;
            if (legacy && legacy->IsString() && valid_name(legacy->StringOrEmpty()) &&
                find_texture(root, legacy->StringOrEmpty())) {
                const auto read_pair = [&](const char* property) -> std::array<float, 2> {
                    const auto* pair = entry->Find(property);
                    if (!pair || !pair->IsArray() || pair->ArrayOrEmpty().size() < 2)
                        return {};
                    return {static_cast<float>(std::max(0.0, pair->ArrayOrEmpty()[0].NumberOr(0))),
                            static_cast<float>(std::max(0.0, pair->ArrayOrEmpty()[1].NumberOr(0)))};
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

std::shared_ptr<const image> assets::pixels(std::string_view reference, std::string_view file_system) const {
    const auto asset = texture(reference, file_system);
    if (!asset)
        return nullptr;
    std::string key = asset->path.string();
    if (asset->path.empty()) {
        key.push_back('\0');
        key.append(file_system);
        key.push_back('\0');
        key.append(asset->resource_path);
    }
    if (auto it = pixels_.find(key); it != pixels_.end())
        return it->second;
    std::optional<image> decoded;
    if (!asset->path.empty()) {
        decoded = load_image(asset->path);
    } else if (const auto bytes = read(asset->resource_path, file_system)) {
        const auto* data = reinterpret_cast<const std::uint8_t*>(bytes->data());
        decoded = decode_image({data, bytes->size()});
    }
    auto result = decoded ? std::make_shared<const image>(std::move(*decoded)) : nullptr;
    if (pixels_.size() >= 2048)
        pixels_.clear();
    pixels_.emplace(std::move(key), result);
    return result;
}

void assets::invalidate() {
    textures_.clear();
    pixels_.clear();
    archives_.clear();
    compatibility_textures_.reset();
    std::lock_guard lock(listings_mutex);
    listings.clear();
}
}
