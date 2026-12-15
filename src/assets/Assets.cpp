#include <jsonui/assets.hpp>
#include <jsonui/detail/FileIo.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>

namespace jsonui {
namespace fs = std::filesystem;

namespace {
std::string fold_ascii(std::string text) {
    for (auto& c : text)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c + ('a' - 'A'));
    return text;
}

std::optional<fs::path> safe_file(const fs::path& root, const fs::path& relative) {
    if (relative.empty() || relative.is_absolute() || relative.has_root_name())
        return {};
    for (const auto& piece : relative)
        if (piece == ".." || piece == ".")
            return {};
    std::error_code error;
    const auto base = fs::weakly_canonical(root, error);
    if (error)
        return {};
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
            std::optional<fs::path> match;
            const auto folded = fold_ascii(piece.string());
            for (fs::directory_iterator it(candidate, fs::directory_options::skip_permission_denied, error),
                 end;
                 !error && it != end; it.increment(error)) {
                if (fold_ascii(it->path().filename().string()) != folded)
                    continue;
                if (match)
                    return {};
                match = it->path();
            }
            if (error || !match)
                return {};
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

std::pair<int, int> image_size(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::array<unsigned char, 24> bytes{};
    in.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
    if (in.gcount() >= 24 && bytes[0] == 137 && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G' &&
        bytes[12] == 'I' && bytes[13] == 'H' && bytes[14] == 'D' && bytes[15] == 'R') {
        auto be32 = [&](int offset) {
            return (uint32_t(bytes[offset]) << 24) | (uint32_t(bytes[offset + 1]) << 16) |
                   (uint32_t(bytes[offset + 2]) << 8) | bytes[offset + 3];
        };
        auto w = be32(16), h = be32(20);
        if (w && h && w <= 16384 && h <= 16384)
            return {int(w), int(h)};
    }
    if (in.gcount() >= 18 && fold_ascii(path.extension().string()) == ".tga") {
        const int w = bytes[12] | bytes[13] << 8, h = bytes[14] | bytes[15] << 8;
        if (w && h && w <= 16384 && h <= 16384)
            return {w, h};
    }
    return {};
}
}

assets::assets(std::vector<fs::path> roots) : roots_(std::move(roots)) {
}

std::optional<fs::path> assets::resolve(std::string_view name) const {
    if (name.find('\\') != std::string_view::npos || name.find(':') != std::string_view::npos ||
        name.find('\0') != std::string_view::npos)
        return {};
    for (const auto& root : roots_)
        if (auto path = safe_file(root, fs::path(name)))
            return path;
    return {};
}

std::optional<texture_asset> assets::texture(std::string_view ref) const {
    const std::string key(ref);
    if (auto it = textures_.find(key); it != textures_.end())
        return it->second;
    std::optional<texture_asset> result;
    fs::path name(ref);
    std::optional<fs::path> image;

    if (ref.find('\\') == std::string_view::npos && ref.find(':') == std::string_view::npos &&
        ref.find('\0') == std::string_view::npos) {
        for (const auto& root : roots_) {
            if (name.has_extension())
                image = safe_file(root, name);
            else {
                image = safe_file(root, fs::path(key + ".png"));
                if (!image)
                    image = safe_file(root, fs::path(key + ".tga"));
            }
            if (image)
                break;
        }
    }
    if (image) {
        auto [w, h] = image_size(*image);
        result = texture_asset{*image, w, h, {}};
        name.replace_extension(".json");
        if (auto sidecar = resolve(name.generic_string())) {
            std::string text, error;
            json::Value value;
            if (file::Read(*sidecar, text) && json::Value::Parse(text, value, error))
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
        auto path = safe_file(root, fs::path("texts") / (std::string(lang) + ".lang"));
        if (!path)
            return;
        std::string text;
        if (!file::Read(*path, text))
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

std::shared_ptr<const image> assets::pixels(std::string_view reference) const {
    const auto texture = this->texture(reference);
    if (!texture)
        return nullptr;
    const auto key = texture->path.string();
    if (auto it = pixels_.find(key); it != pixels_.end())
        return it->second;
    std::shared_ptr<const image> decoded;
    if (auto img = load_image(texture->path))
        decoded = std::make_shared<const image>(std::move(*img));
    if (pixels_.size() >= 2048)
        pixels_.clear();
    pixels_.emplace(key, decoded);
    return decoded;
}

void assets::invalidate() {
    textures_.clear();
    pixels_.clear();
}
}
