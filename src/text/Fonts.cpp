#include <jsonui/detail/FileIo.hpp>
#include <jsonui/detail/FontKind.hpp>
#include <jsonui/text.hpp>
#include <jsonui/value.hpp>

#include <jsonui/font8x8.hpp>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include <stb_truetype.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <array>
#include <bitset>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <optional>
#include <unordered_map>

namespace jsonui {
namespace fs = std::filesystem;

std::uint32_t pack_color(float r, float g, float b, float a) noexcept {
    const auto c = [](float v) {
        return static_cast<std::uint32_t>(
            std::lround(std::clamp(std::isfinite(v) ? v : 0.f, 0.f, 1.f) * 255.f));
    };
    return c(r) | (c(g) << 8) | (c(b) << 16) | (c(a) << 24);
}

float font_size_multiplier(std::string_view name) noexcept {
    if (name == "small")
        return .5f;
    if (name == "large")
        return 2.f;
    if (name == "extra_large")
        return 4.f;
    return 1.f;
}

namespace {
constexpr unsigned Grid = 16, Cells = 256;
constexpr float LayoutSize = 8.f, SpaceAdvance = 4.f;

// Cell order of the Bedrock ascii sheets (default8 / ascii_sga): code page 437-style extras around ASCII.
constexpr std::array<char32_t, Cells> Sheet{
    192,  193,  194,  200,  202,  203,  205,  211,  212,  213,  218,  223,  227,  245,  287,  304,
    305,  338,  339,  350,  351,  372,  373,  382,  519,  167,  169,  8482, 174,  8211, 8216, 8217,
    32,   33,   34,   35,   36,   37,   38,   39,   40,   41,   42,   43,   44,   45,   46,   47,
    48,   49,   50,   51,   52,   53,   54,   55,   56,   57,   58,   59,   60,   61,   62,   63,
    64,   65,   66,   67,   68,   69,   70,   71,   72,   73,   74,   75,   76,   77,   78,   79,
    80,   81,   82,   83,   84,   85,   86,   87,   88,   89,   90,   91,   92,   93,   94,   95,
    96,   97,   98,   99,   100,  101,  102,  103,  104,  105,  106,  107,  108,  109,  110,  111,
    112,  113,  114,  115,  116,  117,  118,  119,  120,  121,  122,  123,  124,  125,  126,  8220,
    199,  252,  233,  226,  228,  224,  229,  231,  234,  235,  232,  239,  238,  236,  196,  197,
    201,  230,  198,  244,  246,  242,  251,  249,  255,  214,  220,  162,  163,  165,  8359, 402,
    225,  237,  243,  250,  241,  209,  170,  186,  191,  8221, 172,  189,  188,  161,  171,  187,
    9617, 9618, 9619, 9474, 9508, 9569, 9570, 9558, 9557, 9571, 9553, 9559, 9565, 9564, 9563, 9488,
    9492, 9524, 9516, 9500, 9472, 9532, 9566, 9567, 9562, 9556, 9577, 9574, 9568, 9552, 9580, 9575,
    9576, 9572, 9573, 9561, 9560, 9554, 9555, 9579, 9578, 9496, 9484, 9608, 9604, 9612, 9616, 9600,
    945,  946,  915,  960,  931,  963,  956,  964,  934,  920,  937,  948,  8734, 8709, 8712, 8745,
    8801, 177,  8805, 8804, 8992, 8993, 247,  8776, 176,  8729, 183,  8730, 8319, 178,  9632, 8212};

std::optional<unsigned> ascii_cell(char32_t code) {
    if (code >= 32 && code <= 126)
        return static_cast<unsigned>(code);
    const auto it = std::ranges::find(Sheet, code);
    return it == Sheet.end() ? std::nullopt
                             : std::optional<unsigned>(static_cast<unsigned>(it - Sheet.begin()));
}

bool icon_code(char32_t c) {
    return c >= 0xe000 && c <= 0xf8ff;
}

bool combining_code(char32_t c) {
    return c == 0xe31 || (c >= 0xe34 && c <= 0xe3a) || (c >= 0xe47 && c <= 0xe4e);
}

std::optional<char32_t> take_utf8(std::string_view& in) {
    if (in.empty())
        return std::nullopt;
    const auto b0 = static_cast<unsigned char>(in[0]);
    int n = b0 < 0x80 ? 1 : (b0 >> 5) == 6 ? 2 : (b0 >> 4) == 14 ? 3 : (b0 >> 3) == 30 ? 4 : 0;
    if (n == 0 || static_cast<size_t>(n) > in.size()) {
        in.remove_prefix(1);
        return 0xfffd;
    }
    char32_t c = n == 1 ? b0 : n == 2 ? (b0 & 0x1f) : n == 3 ? (b0 & 0x0f) : (b0 & 0x07);
    for (int i = 1; i < n; ++i) {
        const auto b = static_cast<unsigned char>(in[static_cast<size_t>(i)]);
        if ((b & 0xc0) != 0x80) {
            in.remove_prefix(1);
            return 0xfffd;
        }
        c = (c << 6) | (b & 0x3f);
    }
    in.remove_prefix(static_cast<size_t>(n));
    return c;
}

std::string page_stem(std::string_view prefix, char32_t code) {
    constexpr std::string_view hex{"0123456789ABCDEF"};
    std::string stem(prefix);
    const auto page = code / Cells;
    stem += hex[(page / Grid) % Grid];
    stem += hex[page % Grid];
    return stem;
}

std::optional<unsigned> palette(char32_t c) {
    constexpr std::string_view codes{"0123456789abcdefghijmnpqstuv"};
    constexpr std::array<unsigned, 28> rgb{
        0,        0x0000aa, 0x00aa00, 0x00aaaa, 0xaa0000, 0xaa00aa, 0xffaa00, 0xaaaaaa, 0x555555, 0x5555ff,
        0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff, 0xded605, 0xe3d4d1, 0xcecaca, 0x443a3b,
        0x971607, 0xb4684d, 0xdeb12d, 0x11a036, 0x2cbaa8, 0x21497b, 0x9a5cc6, 0xec7214};
    const auto i = c <= 127 ? codes.find(static_cast<char>(c)) : std::string_view::npos;
    if (i == std::string_view::npos)
        return std::nullopt;
    const auto v = rgb[i];
    return (v >> 16) | (v & 0xff00) | ((v & 255) << 16);
}

std::uint32_t shadow_tint(std::uint32_t c) {
    return (c & 0xff000000u) | (((c & 0xfcfcfcu) >> 2) & 0x3f3f3fu);
}

enum class face_format { bitmap, msdf, truetype };

struct range {
    std::uint32_t first = 0, last = 0;
};

struct face_def {
    face_format format = face_format::bitmap;
    std::string file, ascii_file, unicode_prefix;
};

struct font_ref {
    std::string name, language, bound;
    std::vector<range> ranges;
    float scale = 0;

    std::string_view slot() const {
        return bound.empty() ? std::string_view(name) : std::string_view(bound);
    }
};

struct metrics {
    float scale = 1;
    float wrap_height = 10;
    float first_line = 0; // Explicit outline-font cell height, when known.
};

struct alias_def {
    std::vector<font_ref> refs;
    float scale_override = 0;
    metrics m;
};

struct bitmap_scales {
    float base = 1;
    std::vector<std::pair<range, float>> ranges;
};

struct bitmap_page {
    int page = -1;
    unsigned cell_w = 0, cell_h = 0;
    // Texels from the line's top to the cell's: letter sheets with tall cells start above it.
    float top = 0;
    bool tall = false;
    std::array<float, Cells> advances{}, offsets{};
    std::bitset<Cells> occupied;
};

struct smooth_page {
    int page = -1;
    std::array<float, Cells> advances{};
};

struct truetype {
    std::vector<unsigned char> bytes;
    stbtt_fontinfo info{};
    bool valid = false;
    float pixel_scale = 0; // texels per font unit in the 64-texel cell
    float em_scale = 0;    // em-normalized units per font unit
    int baseline = 0;      // texel row of the baseline
};

struct face_glyph {
    float x = 0, y = 0, w = 0, h = 0; // layout units
    float advance = 0;
    rect uv; // texels
    int page = -1;
    glyph_kind kind = glyph_kind::bitmap;
    bool occupied = false, ascii = false, icon = false, smooth_bitmap = false, backend = false;
    float ink_scale = 1, scale = 1;
};

const std::array<std::string_view, 9> NativeFonts{"DefaultFont", "RuneFont", "UIFont", "UnicodeFont",
    "SmoothFontLatin", "SmoothSmall", "MinecraftTen", "MinecraftSeven", "MinecraftFive"};

engine::FontKind theme_kind(std::string_view name) {
    using engine::FontKind;
    if (name == "MinecraftTen") return FontKind::Ten;
    if (name == "MinecraftSeven") return FontKind::Seven;
    if (name == "MinecraftFive") return FontKind::Five;
    if (name.empty() || (name.front() != 'M' && name.front() != 'm')) return FontKind::Bitmap;
    return engine::ParseFontKind(name);
}

bool native_font(std::string_view name) {
    return std::ranges::find(NativeFonts, name) != NativeFonts.end();
}

std::string_view slot_of(std::string_view name) {
    if (name.empty() || name == "default")
        return "DefaultFont";
    if (name == "unicode")
        return "UnicodeFont";
    if (name == "smooth")
        return "SmoothFontLatin";
    if (name == "rune")
        return "RuneFont";
    switch (theme_kind(name)) {
    case engine::FontKind::Ten: return "MinecraftTen";
    case engine::FontKind::Seven: return "MinecraftSeven";
    case engine::FontKind::Five: return "MinecraftFive";
    default: return name;
    }
}

std::optional<std::uint32_t> json_unsigned(const json::Value* v, std::uint32_t maximum) {
    if (!v)
        return std::nullopt;
    if (v->IsNumber() && v->NumberOr() >= 0 && v->NumberOr() <= maximum &&
        v->NumberOr() == std::floor(v->NumberOr()))
        return static_cast<std::uint32_t>(v->NumberOr());
    if (v->IsString()) {
        auto s = v->StringOrEmpty();
        int base = 10;
        if (s.starts_with("0x") || s.starts_with("0X")) {
            s = s.substr(2);
            base = 16;
        }
        char* end = nullptr;
        const auto n = std::strtoul(s.c_str(), &end, base);
        if (!s.empty() && end == s.c_str() + s.size() && n <= maximum)
            return static_cast<std::uint32_t>(n);
    }
    return std::nullopt;
}

template <class F> void each_entry(const json::Value* group, std::string_view name_field, F&& visit) {
    if (!group)
        return;
    if (group->IsArray()) {
        for (const auto& item : group->ArrayOrEmpty())
            visit(std::string_view{}, item);
    } else if (group->IsObject() && !group->Find(name_field)) {
        for (const auto& [key, item] : group->ObjectOrEmpty())
            visit(std::string_view(key), item);
    } else if (group->IsObject())
        visit(std::string_view{}, *group);
}

void read_ranges(const json::Value* list, std::string_view first_key, std::string_view last_key,
                 std::vector<range>& out) {
    if (!list)
        return;
    const auto visit = [&](const json::Value& r) {
        const auto first = json_unsigned(r.IsObject() ? r.Find(first_key) : &r, 0x10ffff);
        const auto last = r.IsObject() ? json_unsigned(r.Find(last_key), 0x10ffff) : first;
        if (first && last && *last >= *first)
            out.push_back({*first, *last});
    };
    if (list->IsArray())
        for (const auto& item : list->ArrayOrEmpty())
            visit(item);
    else
        visit(*list);
}

// Rasterizes a public-domain 8x8 glyph into an RGBA cell (white ink, alpha coverage).
void blit8x8(image& target, unsigned cell, const std::uint8_t (&rows)[8], int shift = 0) {
    const int cw = target.width / static_cast<int>(Grid), ch = target.height / static_cast<int>(Grid);
    const int x0 = static_cast<int>(cell % Grid) * cw, y0 = static_cast<int>(cell / Grid) * ch;
    for (int y = 0; y < 8 && y < ch; ++y)
        for (int x = 0; x < 8 && x < cw; ++x)
            if (rows[y] & (1u << x)) {
                const int px = x0 + std::clamp(x + shift, 0, cw - 1);
                auto* p = target.rgba.data() +
                          (std::size_t(y0 + y) * std::size_t(target.width) + std::size_t(px)) * 4;
                p[0] = p[1] = p[2] = p[3] = 255;
            }
}

// The VGA-derived fallback glyphs sit one row low and are wider than Bedrock's; lift and keep them.
const std::uint8_t* fallback_rows(char32_t c) {
    if (c < 128)
        return font8x8::basic[c];
    if (c >= font8x8::ext_latin_first && c < font8x8::ext_latin_first + 96)
        return font8x8::ext_latin[c - font8x8::ext_latin_first];
    return nullptr;
}

image blank_sheet() {
    image out;
    out.width = out.height = 128;
    out.rgba.assign(std::size_t(128) * 128 * 4, 0);
    return out;
}

image fallback_ascii_sheet(bool rune) {
    auto sheet = blank_sheet();
    for (unsigned cell = 0; cell < Cells; ++cell) {
        const char32_t c = Sheet[cell];
        if (rune && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
            const auto letter = static_cast<unsigned>((c | 0x20) - 'a');
            blit8x8(sheet, cell, font8x8::sga[letter]);
            continue;
        }
        if (const auto* rows = fallback_rows(c)) {
            std::uint8_t copy[8];
            std::memcpy(copy, rows, 8);
            blit8x8(sheet, cell, copy);
        }
    }
    return sheet;
}

image fallback_unicode_page(unsigned page) {
    auto sheet = blank_sheet();
    for (unsigned cell = 0; cell < Cells; ++cell) {
        const char32_t c = page * Cells + cell;
        if (const auto* rows = fallback_rows(c)) {
            std::uint8_t copy[8];
            std::memcpy(copy, rows, 8);
            blit8x8(sheet, cell, copy);
        }
    }
    return sheet;
}

image fallback_notfound() {
    auto sheet = blank_sheet();
    std::uint8_t box[8] = {0x7f, 0x41, 0x41, 0x41, 0x41, 0x41, 0x7f, 0x00};
    blit8x8(sheet, 0xfd, box);
    return sheet;
}
}

std::vector<fs::path> default_fallback_dirs() {
    std::vector<fs::path> dirs;
    if (const char* env = std::getenv("JSONUI_FONT_DIR"); env && *env)
        dirs.emplace_back(env);
#ifdef JSONUI_WEB_FONT_DIR
    dirs.emplace_back(JSONUI_WEB_FONT_DIR);
#endif
#ifdef JSONUI_FALLBACK_FONT_DIR
    dirs.emplace_back(JSONUI_FALLBACK_FONT_DIR);
#endif
    return dirs;
}

struct unifont_glyph {
    std::array<std::uint8_t, 32> rows{}; // 16 rows of 16 bits (8-wide glyphs use the left byte)
    bool wide = false;
};

struct font_system::impl {
    std::vector<fs::path> roots;
    std::vector<fs::path> fallback_dirs = default_fallback_dirs();
    mutable bool unifont_loaded = false;
    mutable std::unordered_map<char32_t, unifont_glyph> unifont;
    mutable std::optional<std::string> noto_path;
    mutable bool noto_checked = false;
    std::string locale = "en_US";
    std::map<std::string, face_def, std::less<>> faces;
    std::map<std::string, alias_def, std::less<>> aliases;
    std::map<std::string, bitmap_scales, std::less<>> scales;
    std::map<std::string, char32_t, std::less<>> emoticons;
    std::vector<std::string> registration;
    bool pack_default = false;

    mutable std::vector<std::shared_ptr<const image>> pages;
    mutable std::map<std::string, std::optional<bitmap_page>, std::less<>> bitmaps;
    mutable std::map<std::string, std::optional<smooth_page>, std::less<>> smooths;
    mutable std::map<std::string, std::optional<std::map<char32_t, char32_t>>, std::less<>> remaps;
    mutable std::map<std::string, std::shared_ptr<truetype>, std::less<>> fonts;
    mutable std::map<engine::FontKind, truetype*> theme_fonts;
    mutable std::map<std::pair<const truetype*, char32_t>, std::optional<face_glyph>> ttf_glyphs;

    struct MetricKey {
        std::string text, font, backup;
        // These are the only style fields consulted by the metrics path.
        std::array<uint32_t, 4> dimensions;
        uint8_t flags;
        bool operator==(const MetricKey&) const = default;
    };
    struct MetricHash {
        size_t operator()(const MetricKey& k) const noexcept {
            size_t h = std::hash<std::string>{}(k.text);
            const auto mix = [&](size_t x) { h ^= x + size_t{0x9e3779b9u} + (h << 6) + (h >> 2); };
            mix(std::hash<std::string>{}(k.font));
            mix(std::hash<std::string>{}(k.backup));
            for (auto x : k.dimensions) mix(x);
            mix(k.flags);
            return h;
        }
    };
    mutable std::unordered_map<MetricKey, text_layout, MetricHash> metric_cache;

    std::optional<fs::path> find(std::string_view relative) const {
        const auto try_path = [&](const std::string& rel) -> std::optional<fs::path> {
            for (const auto& root : roots) {
                std::error_code error;
                auto path = root / fs::path(rel);
                if (fs::is_regular_file(path, error))
                    return path;
            }
            return std::nullopt;
        };
        if (!locale.empty() && relative.starts_with("font/"))
            if (auto local = try_path("texts/" + locale + "/" + std::string(relative)))
                return local;
        return try_path(std::string(relative));
    }

    std::optional<fs::path> fallback_file(std::string_view name) const {
        for (const auto& dir : fallback_dirs) {
            std::error_code error;
            auto path = dir / fs::path(name);
            if (fs::is_regular_file(path, error))
                return path;
        }
        return std::nullopt;
    }

    // GNU Unifont .hex: "XXXX:hexbits", 32 hex digits for 8x16 glyphs, 64 for 16x16.
    const std::unordered_map<char32_t, unifont_glyph>& unifont_table() const {
        if (unifont_loaded)
            return unifont;
        unifont_loaded = true;
        auto path = fallback_file("unifont.hex");
        std::string text;
        if (!path || !file::Read(*path, text))
            return unifont;
        const auto hex = [](char c) {
            return c >= '0' && c <= '9'   ? c - '0'
                   : c >= 'A' && c <= 'F' ? c - 'A' + 10
                   : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                          : -1;
        };
        std::size_t at = 0;
        while (at < text.size()) {
            const auto end = std::min(text.find('\n', at), text.size());
            std::string_view line(text.data() + at, end - at);
            at = end + 1;
            if (!line.empty() && line.back() == '\r')
                line.remove_suffix(1);
            const auto colon = line.find(':');
            if (colon == std::string_view::npos || colon == 0 || colon > 6)
                continue;
            std::uint32_t code = 0;
            bool ok = true;
            for (char c : line.substr(0, colon)) {
                const int v = hex(c);
                ok &= v >= 0;
                code = code * 16 + static_cast<std::uint32_t>(std::max(v, 0));
            }
            const auto bits = line.substr(colon + 1);
            if (!ok || (bits.size() != 32 && bits.size() != 64) || code > 0xffff)
                continue;
            unifont_glyph g;
            g.wide = bits.size() == 64;
            for (std::size_t row = 0; row < 16; ++row) {
                const std::size_t per = g.wide ? 4 : 2;
                for (std::size_t b = 0; b < per / 2; ++b) {
                    const int hi = hex(bits[row * per + b * 2]), lo = hex(bits[row * per + b * 2 + 1]);
                    g.rows[row * 2 + b] = static_cast<std::uint8_t>(std::max(hi, 0) * 16 + std::max(lo, 0));
                }
            }
            unifont.emplace(static_cast<char32_t>(code), g);
        }
        return unifont;
    }

    // A Bedrock-format unicode page (256x256, 16-texel cells) rendered from Unifont.
    std::optional<image> unifont_page(unsigned page) const {
        const auto& table = unifont_table();
        if (table.empty() || page > 0xff)
            return std::nullopt;
        image out;
        out.width = out.height = 256;
        out.rgba.assign(256 * 256 * 4, 0);
        bool any = false;
        for (unsigned cell = 0; cell < Cells; ++cell) {
            const auto it = table.find(static_cast<char32_t>(page * Cells + cell));
            if (it == table.end())
                continue;
            const auto& g = it->second;
            const int x0 = static_cast<int>(cell % Grid) * 16, y0 = static_cast<int>(cell / Grid) * 16;
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < (g.wide ? 16 : 8); ++x) {
                    const std::uint8_t byte = g.rows[static_cast<std::size_t>(y * 2 + x / 8)];
                    if (!(byte & (0x80u >> (x % 8))))
                        continue;
                    auto* p = out.rgba.data() + (std::size_t(y0 + y) * 256 + std::size_t(x0 + x)) * 4;
                    p[0] = p[1] = p[2] = p[3] = 255;
                    any = true;
                }
        }
        if (!any)
            return std::nullopt;
        return out;
    }

    // Noto Sans stands in for Bedrock's smooth (MSDF Noto Sans) pages when a pack ships none.
    std::string noto() const {
        if (!noto_checked) {
            noto_checked = true;
            if (auto path = fallback_file("NotoSans.ttf"))
                noto_path = path->string();
        }
        return noto_path.value_or(std::string());
    }

    std::optional<std::string> read(std::string_view relative) const {
        auto path = find(relative);
        std::string text;
        if (!path || !file::Read(*path, text))
            return std::nullopt;
        return text;
    }

    int add_page(image img) const {
        pages.push_back(std::make_shared<const image>(std::move(img)));
        return static_cast<int>(pages.size() - 1);
    }

    static std::optional<bitmap_page> scan(const image& img, std::optional<unsigned> unicode_page) {
        if (img.empty() || img.width % static_cast<int>(Grid) || img.height % static_cast<int>(Grid))
            return std::nullopt;
        bitmap_page out;
        out.cell_w = static_cast<unsigned>(img.width) / Grid;
        out.cell_h = static_cast<unsigned>(img.height) / Grid;
        const float scale = unicode_page && *unicode_page >= 0xE0 && *unicode_page <= 0xF8
                                ? 1.f
                                : LayoutSize / static_cast<float>(out.cell_w);
        for (unsigned cell = 0; cell < Cells; ++cell) {
            const unsigned xb = (cell % Grid) * out.cell_w, yb = (cell / Grid) * out.cell_h;
            unsigned left = out.cell_w, right = 0;
            for (unsigned y = 0; y < out.cell_h; ++y)
                for (unsigned x = 0; x < out.cell_w; ++x)
                    if (img.pixel(static_cast<int>(xb + x), static_cast<int>(yb + y))[3]) {
                        left = std::min(left, x);
                        right = std::max(right, x);
                    }
            out.occupied.set(cell, left != out.cell_w);
            if (!unicode_page) {
                out.advances[cell] = cell == 0x20         ? SpaceAdvance
                                     : left == out.cell_w ? 1.f
                                                          : scale * static_cast<float>(right + 1) + 1.f;
            } else if (left == out.cell_w ||
                       (*unicode_page == 0 && (cell == 0 || cell == 0x20 || cell == 0xa0))) {
                out.advances[cell] = SpaceAdvance;
            } else {
                out.advances[cell] = scale * static_cast<float>(right - left + 1) + 1.f;
                out.offsets[cell] = (1.f - static_cast<float>(left)) * scale;
            }
        }
        return out;
    }

    // A letter sheet (default8, ascii_sga) whose .json gives it cells taller than wide
    // ("ascii_character_height" texels, drawn "ascii_character_y_offset" texels off the line's
    // top): 16 columns, as many whole rows as fit, the further cells in <stem>_1, <stem>_2...
    // Returns the cells as one 16 x 16 sheet and the offset. The .json and the further files count
    // only next to the sheet: a pack's own default8.png of square cells is not what the game's .json
    // describes.
    std::optional<std::pair<image, float>> tall_sheet(std::string_view stem, const image& first) const {
        auto drawn = find(std::string(stem) + ".png");
        if (!drawn)
            drawn = find(std::string(stem) + ".tga");
        const auto beside = [&](const std::string& name) {
            auto path = find(name);
            return path && drawn && path->parent_path() == drawn->parent_path() ? path : std::nullopt;
        };
        const auto description = beside(std::string(stem) + ".json");
        std::string text;
        if (!description || !file::Read(*description, text) || first.empty() ||
            first.width % static_cast<int>(Grid))
            return std::nullopt;
        json::Value root;
        std::string error;
        if (!json::Value::Parse(text, root, error) || !root.IsObject())
            return std::nullopt;
        const auto* h = root.Find("ascii_character_height");
        const auto* o = root.Find("ascii_character_y_offset");
        const int cell_w = first.width / static_cast<int>(Grid);
        const int cell_h = h ? static_cast<int>(h->NumberOr(0)) : 0;
        if (cell_h <= cell_w || cell_h > 4 * cell_w || first.height < cell_h)
            return std::nullopt;
        image out;
        out.width = first.width;
        out.height = cell_h * static_cast<int>(Grid);
        out.rgba.assign(static_cast<std::size_t>(out.width) * out.height * 4, 0);
        int row = 0;
        image sheet = first;
        for (int n = 1; row < static_cast<int>(Grid); ++n) {
            const int rows = std::min(sheet.height / cell_h, static_cast<int>(Grid) - row);
            if (rows <= 0 || sheet.width != first.width)
                break;
            std::memcpy(out.rgba.data() + static_cast<std::size_t>(row) * cell_h * out.width * 4,
                        sheet.rgba.data(), static_cast<std::size_t>(rows) * cell_h * out.width * 4);
            row += rows;
            auto path = beside(std::string(stem) + "_" + std::to_string(n) + ".png");
            if (!path)
                break;
            auto next = load_image(*path);
            if (!next)
                break;
            sheet = std::move(*next);
        }
        return std::pair{std::move(out), static_cast<float>(o ? o->NumberOr(0) : 0)};
    }

    static std::optional<unsigned> page_number(std::string_view stem) {
        if (stem.size() < 2)
            return std::nullopt;
        const auto hex = [](char c) {
            return c >= '0' && c <= '9'   ? c - '0'
                   : c >= 'A' && c <= 'F' ? c - 'A' + 10
                   : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                          : -1;
        };
        const int hi = hex(stem[stem.size() - 2]), lo = hex(stem.back());
        if (hi < 0 || lo < 0)
            return std::nullopt;
        return static_cast<unsigned>(hi * 16 + lo);
    }

    const bitmap_page* bitmap(std::string_view stem) const {
        if (stem.ends_with(".png") || stem.ends_with(".tga"))
            stem.remove_suffix(4);
        if (auto it = bitmaps.find(stem); it != bitmaps.end())
            return it->second ? &*it->second : nullptr;
        const auto name = stem.substr(stem.rfind('/') + 1);
        std::optional<unsigned> number;
        if (name == "notfound")
            number = Cells;
        else if (name.starts_with("glyph_") || !(name == "default8" || name == "ascii_sga"))
            number = page_number(stem);
        std::optional<image> img;
        for (const char* ext : {".png", ".tga"})
            if (auto path = find(std::string(stem) + ext))
                if ((img = load_image(*path)))
                    break;
        if (!img && stem.starts_with("font/glyph_") && number)
            img = unifont_page(*number);
        if (!img) {
            if (stem == "font/default8" && !unifont_table().empty())
                ; // no ascii sheet: text falls through to the Unifont unicode pages
            else if (stem == "font/default8")
                img = fallback_ascii_sheet(false);
            else if (stem == "font/ascii_sga")
                img = fallback_ascii_sheet(true);
            else if (stem == "font/notfound")
                img = fallback_notfound();
            else if (stem.starts_with("font/glyph_") && number && (*number == 0 || *number == 0xE5))
                img = fallback_unicode_page(*number);
        }
        std::optional<bitmap_page> page;
        if (img) {
            float top = 0;
            bool tall = false;
            if (name == "default8" || name == "ascii_sga")
                if (auto sheet = tall_sheet(stem, *img)) {
                    img = std::move(sheet->first);
                    top = sheet->second;
                    tall = true;
                }
            page = scan(*img, number);
            if (page) {
                page->top = top;
                page->tall = tall;
                page->page = add_page(std::move(*img));
            }
        }
        auto& slot = bitmaps.emplace(std::string(stem), std::move(page)).first->second;
        return slot ? &*slot : nullptr;
    }

    const smooth_page* smooth(const std::string& stem) const {
        if (auto it = smooths.find(stem); it != smooths.end())
            return it->second ? &*it->second : nullptr;
        std::optional<smooth_page> page;
        if (auto data = read(stem + ".fontdata"); data && data->size() == (Cells + 1) * 4) {
            smooth_page out;
            bool ok = true;
            for (unsigned i = 0; i < Cells; ++i) {
                std::uint32_t word = 0;
                for (unsigned b = 0; b < 4; ++b)
                    word |= std::uint32_t(static_cast<unsigned char>((*data)[(i + 1) * 4 + b])) << (b * 8);
                float metric;
                std::memcpy(&metric, &word, 4);
                if (!std::isfinite(metric) || std::fabs(metric) > 1e6f)
                    ok = false;
                out.advances[i] = metric * LayoutSize;
            }
            std::optional<image> img;
            for (const char* ext : {".png", ".tga"})
                if (auto path = find(stem + ext))
                    if ((img = load_image(*path)))
                        break;
            if (ok && img) {
                out.page = add_page(std::move(*img));
                page = out;
            }
        }
        auto& slot = smooths.emplace(stem, std::move(page)).first->second;
        return slot ? &*slot : nullptr;
    }

    const std::map<char32_t, char32_t>* remap_table(const std::string& path) const {
        if (auto it = remaps.find(path); it != remaps.end())
            return it->second ? &*it->second : nullptr;
        std::optional<std::map<char32_t, char32_t>> table;
        if (auto data = read(path); data && data->size() % 4 == 0) {
            table.emplace();
            const auto word = [&](std::size_t o) {
                return static_cast<char32_t>(static_cast<unsigned char>((*data)[o]) |
                                             (static_cast<unsigned char>((*data)[o + 1]) << 8));
            };
            for (std::size_t i = 0; i < data->size(); i += 4)
                table->insert_or_assign(word(i), word(i + 2));
        }
        auto& slot = remaps.emplace(path, std::move(table)).first->second;
        return slot ? &*slot : nullptr;
    }

    truetype* font_file(std::string_view name) const {
        if (auto it = fonts.find(name); it != fonts.end())
            return it->second.get();
        std::shared_ptr<truetype> font;
        for (const char* suffix : {"", ".ttf", ".otf", ".ttc", ".otc"}) {
            std::optional<fs::path> path;
            if (fs::path(name).is_absolute()) {
                std::error_code error;
                if (*suffix == 0 && fs::is_regular_file(fs::path(name), error))
                    path = fs::path(name);
            } else
                path = find(std::string(name) + suffix);
            std::error_code error;
            if (!path || fs::file_size(*path, error) > (64u << 20))
                continue;
            std::string bytes;
            if (!file::Read(*path, bytes) || bytes.size() < 64)
                continue;
            font = std::make_shared<truetype>();
            font->bytes.assign(bytes.begin(), bytes.end());
            const int offset = stbtt_GetFontOffsetForIndex(font->bytes.data(), 0);
            font->valid = offset >= 0 && stbtt_InitFont(&font->info, font->bytes.data(), offset);
            if (font->valid) {
                int ascent = 0, descent = 0, gap = 0;
                stbtt_GetFontVMetrics(&font->info, &ascent, &descent, &gap);
                const int units_per_em = [&] {
                    const float s = stbtt_ScaleForMappingEmToPixels(&font->info, 1.f);
                    return s > 0 ? static_cast<int>(std::lround(1.f / s)) : 1000;
                }();
                if (ascent - descent <= 0)
                    font->valid = false;
                else {
                    font->pixel_scale = 63.f / static_cast<float>(ascent - descent);
                    font->em_scale = 1.f / static_cast<float>(units_per_em);
                    font->baseline = 64 + static_cast<int>(std::lround(descent * font->pixel_scale)) - 1;
                }
            }
            break;
        }
        auto* raw = font.get();
        fonts.emplace(std::string(name), std::move(font));
        return raw;
    }

    truetype* theme_font(engine::FontKind kind) const {
        if (kind == engine::FontKind::Bitmap) return nullptr;
        if (auto it = theme_fonts.find(kind); it != theme_fonts.end()) return it->second;
        // Pack roots win over independently downloaded theme assets, even when the file
        // uses the in-game lower-case name rather than the web theme filename.
        const std::string lower = std::string(engine::FontFamily(kind)) + ".ttf";
        const std::string official = engine::ThemeFontFile(kind);
        truetype* result = nullptr;
        const auto faceName = kind == engine::FontKind::Ten ? "MinecraftTen" :
            kind == engine::FontKind::Seven ? "MinecraftSeven" : "MinecraftFive";
        if (const auto it = faces.find(faceName); it != faces.end() &&
            it->second.format == face_format::truetype && !it->second.file.empty()) {
            auto* candidate = font_file(it->second.file);
            if (candidate && candidate->valid) result = candidate;
        }
        for (const auto& root : roots) {
            if (result) break;
            for (const auto& name : {lower, official, std::string(kind == engine::FontKind::Five ? "MinecraftFive.ttf" : official),
                                     std::string(kind == engine::FontKind::Five ? "minecraft-five-regular.ttf" : lower)}) {
                for (const auto& prefix : {std::string("texts/") + locale + "/font/", std::string("font/")}) {
                    std::error_code ec;
                    const auto path = root / (prefix + name);
                    if (fs::is_regular_file(path, ec)) {
                        auto* candidate = font_file(fs::absolute(path, ec).string());
                        if (candidate && candidate->valid) { result = candidate; break; }
                    }
                }
                if (result) break;
            }
            if (result) break;
        }
        if (!result) {
            if (auto path = fallback_file(official)) {
                std::error_code ec;
                auto* candidate = font_file(fs::absolute(*path, ec).string());
                if (candidate && candidate->valid) result = candidate;
            }
        }
        theme_fonts.emplace(kind, result);
        return result;
    }

    std::optional<face_glyph> ttf_glyph(truetype& font, char32_t code) const {
        const auto key = std::pair{static_cast<const truetype*>(&font), code};
        if (auto it = ttf_glyphs.find(key); it != ttf_glyphs.end())
            return it->second;
        std::optional<face_glyph> result;
        const int index = font.valid ? stbtt_FindGlyphIndex(&font.info, static_cast<int>(code)) : 0;
        if (index > 0) {
            int advance = 0, bearing = 0;
            stbtt_GetGlyphHMetrics(&font.info, index, &advance, &bearing);
            face_glyph g;
            // Pen advance in cell units matching the drawn ink (64-texel cell = 8 units, ink scale 4/3).
            g.advance = static_cast<float>(advance) * font.pixel_scale / 64.f * LayoutSize * (4.f / 3.f);
            g.kind = glyph_kind::coverage;
            g.backend = true;
            g.ink_scale = 4.f / 3.f;
            g.occupied = true;
            g.x = g.y = 0;
            g.w = g.h = LayoutSize;
            int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            stbtt_GetGlyphBitmapBox(&font.info, index, font.pixel_scale, font.pixel_scale, &x0, &y0, &x1,
                                    &y1);
            if (x1 > x0 && y1 > y0) {
                image cell;
                cell.width = cell.height = 64;
                cell.rgba.assign(64 * 64 * 4, 0);
                const int bw = x1 - x0, bh = y1 - y0;
                std::vector<unsigned char> coverage(static_cast<std::size_t>(bw) *
                                                    static_cast<std::size_t>(bh));
                stbtt_MakeGlyphBitmap(&font.info, coverage.data(), bw, bh, bw, font.pixel_scale,
                                      font.pixel_scale, index);
                for (int y = 0; y < bh; ++y)
                    for (int x = 0; x < bw; ++x) {
                        const int tx = x0 + x, ty = font.baseline + y0 + y;
                        if (tx < 0 || tx >= 63 || ty < 1 || ty >= 64)
                            continue;
                        auto* p = cell.rgba.data() + (std::size_t(ty) * 64 + std::size_t(tx)) * 4;
                        p[0] = p[1] = p[2] = 255;
                        p[3] = coverage[static_cast<std::size_t>(y) * static_cast<std::size_t>(bw) +
                                        static_cast<std::size_t>(x)];
                    }
                g.page = add_page(std::move(cell));
                g.uv = {0, 0, 64, 64};
            }
            result = g;
        }
        ttf_glyphs.emplace(key, result);
        return result;
    }

    std::optional<face_glyph> bitmap_glyph(std::string_view stem, unsigned cell, bool ascii,
                                           bool icon) const {
        const auto* page = bitmap(stem);
        if (!page)
            return std::nullopt;
        face_glyph g;
        g.x = page->offsets[cell];
        const float texel = LayoutSize / static_cast<float>(page->cell_w);
        g.y = icon ? (LayoutSize - static_cast<float>(page->cell_h)) / 2.f : page->top * texel;
        g.w = icon ? static_cast<float>(page->cell_w) : LayoutSize;
        g.h = icon        ? static_cast<float>(page->cell_h)
              : page->tall ? static_cast<float>(page->cell_h) * texel
                           : LayoutSize;
        g.advance = page->advances[cell];
        g.uv = {static_cast<float>((cell % Grid) * page->cell_w),
                static_cast<float>((cell / Grid) * page->cell_h), static_cast<float>(page->cell_w),
                static_cast<float>(page->cell_h)};
        g.page = page->page;
        g.occupied = page->occupied.test(cell);
        g.ascii = ascii;
        g.icon = icon;
        g.smooth_bitmap = page->cell_w > 8 || (page->cell_h > 8 && !page->tall);
        return g;
    }

    std::optional<face_glyph> face(const face_def& def, char32_t code, bool wide) const {
        if (def.format == face_format::bitmap) {
            const auto cell = ascii_cell(code);
            if (!wide && cell && !def.ascii_file.empty())
                if (auto g = bitmap_glyph(def.ascii_file, *cell, true, false);
                    g || def.unicode_prefix.empty())
                    return g;
            if (def.unicode_prefix.empty())
                return std::nullopt;
            return bitmap_glyph(page_stem(def.unicode_prefix, code), code % Cells, false, icon_code(code));
        }
        if (def.format == face_format::msdf) {
            const auto* page = smooth(page_stem(def.file, code));
            if (!page)
                return std::nullopt;
            const unsigned cell = code % Cells;
            const auto* img = pages[static_cast<std::size_t>(page->page)].get();
            const float cw = static_cast<float>(img->width) / Grid,
                        ch = static_cast<float>(img->height) / Grid;
            face_glyph g;
            g.page = page->page;
            g.kind = glyph_kind::sdf;
            g.uv = {static_cast<float>(cell % Grid) * cw, static_cast<float>(cell / Grid) * ch, cw, ch};
            g.advance = page->advances[cell];
            g.occupied = g.advance > 0;
            g.w = g.h = LayoutSize;
            return g;
        }
        auto* font = font_file(def.file);
        if ((!font || !font->valid) && !noto().empty())
            font = font_file(noto());
        if (!font || !font->valid)
            return std::nullopt;
        return ttf_glyph(*font, code);
    }

    // Smooth face without pack pages: Noto Sans outlines laid out like the MSDF pages
    // (8-unit cell, unit ink scale, raw em advances).
    std::optional<face_glyph> smooth_fallback(char32_t code) const {
        const auto path = noto();
        if (path.empty())
            return std::nullopt;
        auto* font = font_file(path);
        if (!font || !font->valid)
            return std::nullopt;
        auto g = ttf_glyph(*font, code);
        if (g)
            g->backend = false;
        return g;
    }

    metrics face_metrics(std::string_view name) const {
        name = slot_of(name);
        if (name == "UIFont") {
            if (locale != "ja_JP")
                return {};
            name = "SmoothSmall";
        }
        if (auto a = aliases.find(name); a != aliases.end())
            return a->second.m;
        if (const auto kind = theme_kind(name); kind != engine::FontKind::Bitmap &&
            (!faces.contains(name) || faces.find(name)->second.format == face_format::truetype)) {
            if (const auto* font = theme_font(kind)) {
                // The theme glyphs are scaled to the requested em, not the 8-unit bitmap cell.
                // Match the line box to the actual glyph cell used by named().
                const float cell = 64.f * engine::FontEm(kind) * font->em_scale / font->pixel_scale;
                return {1.f, std::max(9.f, cell), cell};
            }
            return {};
        }
        if (auto f = faces.find(name); f != faces.end() && f->second.format == face_format::truetype)
            return {4.f / 3.f, 7.5f};
        if (auto s = scales.find(name); s != scales.end())
            return {s->second.base, 10.f * s->second.base};
        return {};
    }

    const alias_def* alias(std::string_view name) const {
        if (name == "UIFont")
            return nullptr;
        auto it = aliases.find(name);
        return it != aliases.end() && !it->second.refs.empty() ? &it->second : nullptr;
    }

    bool known(std::string_view name) const {
        name = slot_of(name);
        return native_font(name) || faces.contains(name) || aliases.contains(name);
    }

    std::optional<face_glyph> named(std::string_view name, char32_t code, bool wide, unsigned depth,
                                    unsigned& budget) const {
        if (depth >= 12 || budget == 0)
            return std::nullopt;
        --budget;
        if (name == "UIFont" && locale == "ja_JP")
            name = "SmoothSmall";
        if (const auto* a = alias(name)) {
            const auto& refs = a->refs;
            unsigned visits = 0;
            for (const auto& ref : refs) {
                if (++visits > 128 || budget == 0)
                    break;
                if (&ref != &refs.back() &&
                    ((!ref.language.empty() && ref.language != locale) ||
                     (!ref.ranges.empty() && std::ranges::none_of(ref.ranges, [&](range r) {
                         return code >= r.first && code <= r.last;
                     }))))
                    continue;
                if (auto g = named(ref.slot(), code, wide, depth + 1, budget);
                    g && (&ref == &refs.back() || g->occupied || code == U' ' || combining_code(code)))
                    return g;
            }
            return std::nullopt;
        }
        auto it = name == "UIFont" ? faces.end() : faces.find(name);
        face_def builtin;
        if (const auto kind = theme_kind(name); kind != engine::FontKind::Bitmap &&
            (it == faces.end() || it->second.format == face_format::truetype)) {
            if (auto* font = theme_font(kind)) {
                if (auto g = ttf_glyph(*font, code)) {
                    // Use the same 10/8 GUI-unit em sizes as the Perlin game renderer.
                    const float factor = engine::FontEm(kind) * font->em_scale * 64.f /
                        (font->pixel_scale * LayoutSize * (4.f / 3.f));
                    g->advance *= factor;
                    g->ink_scale *= factor;
                    return g;
                }
            }
            return named("DefaultFont", code, wide, depth + 1, budget);
        }
        if (it == faces.end()) {
            if (name == "SmoothFontLatin" || name == "SmoothSmall") {
                builtin.format = face_format::msdf;
                builtin.file = "font/smooth/smooth_";
                // Without smooth pages: Noto Sans (the font the pages are generated from), then the
                // bitmap faces if no fallback font is installed.
                if (!smooth(page_stem(builtin.file, code))) {
                    if (auto g = smooth_fallback(code))
                        return g;
                    builtin.format = face_format::bitmap;
                    builtin.ascii_file = "font/default8";
                    builtin.unicode_prefix = "font/glyph_";
                    builtin.file.clear();
                }
            } else if (name == "DefaultFont" || name == "UIFont" || name == "UnicodeFont" ||
                       name == "RuneFont") {
                if (name != "UnicodeFont")
                    builtin.ascii_file = name == "RuneFont" ? "font/ascii_sga" : "font/default8";
                if (name != "RuneFont")
                    builtin.unicode_prefix = "font/glyph_";
            } else
                return std::nullopt;
        }
        auto g = face(it == faces.end() ? builtin : it->second, code, wide);
        if (g && g->icon)
            g->ink_scale = face_metrics(name).scale;
        return g;
    }

    float measurement_scale(std::string_view name, char32_t code) const {
        name = slot_of(name);
        if (name == "UIFont") {
            if (locale != "ja_JP")
                return 1;
            name = "SmoothSmall";
        }
        if (const auto* a = alias(name)) {
            for (const auto& ref : a->refs)
                if (ref.scale > 0 && (ref.language.empty() || ref.language == locale) &&
                    (ref.ranges.empty() || std::ranges::any_of(ref.ranges, [&](range r) {
                         return code >= r.first && code <= r.last;
                     })))
                    return std::clamp(ref.scale, .01f, 256.f);
            return a->m.scale;
        }
        if (auto it = scales.find(name); it != scales.end()) {
            for (const auto& [r, s] : it->second.ranges)
                if (code >= r.first && code < r.last)
                    return s;
            return it->second.base;
        }
        return face_metrics(name).scale;
    }

    char32_t remap(std::string_view name, char32_t code) const {
        name = slot_of(name);
        for (unsigned depth = 0; depth < 12; ++depth) {
            if (name == "UIFont" && locale == "ja_JP")
                name = "SmoothSmall";
            if (const auto* a = alias(name)) {
                name = a->refs.back().slot();
                continue;
            }
            if (name == "UIFont")
                return code;
            auto f = faces.find(name);
            std::string_view prefix;
            if (f != faces.end() && f->second.format == face_format::msdf)
                prefix = f->second.file;
            else if (f == faces.end() && (name == "SmoothFontLatin" || name == "SmoothSmall"))
                prefix = "font/smooth/smooth_";
            else
                return code;
            const auto path = std::string(prefix.substr(0, prefix.rfind('/') + 1)) + "remapping.dat";
            if (const auto* table = remap_table(path))
                if (auto it = table->find(code); it != table->end())
                    return it->second;
            return code;
        }
        return code;
    }

    face_glyph resolve(std::string_view face_name, std::string_view backup, char32_t source, char32_t mapped,
                       bool wide) const {
        const auto glyph_code = [](char32_t v) {
            if (v == 0 || v == 0xa0)
                return U' ';
            return v >= 0x10000 ? U'�' : v;
        };
        unsigned budget = 128;
        std::string_view name = slot_of(face_name);
        if (!known(name))
            name = "DefaultFont";
        auto g = named(name, glyph_code(mapped), wide, 0, budget);
        if (!g && !backup.empty() && backup != face_name && known(backup))
            g = named(slot_of(backup), glyph_code(remap(backup, source)), wide, 0, budget);
        if (!g)
            g = bitmap_glyph("font/notfound", 0xfd, false, false);
        auto result = g.value_or(face_glyph{});
        if (!g)
            result.advance = SpaceAdvance;
        result.scale = measurement_scale(name, mapped);
        // Outline glyphs already advance by their drawn ink; only explicit alias scales apply.
        if (result.kind == glyph_kind::coverage && result.scale == 4.f / 3.f)
            result.scale = 1;
        return result;
    }

    void read_metadata() {
        faces.clear();
        aliases.clear();
        scales.clear();
        emoticons.clear();
        registration.clear();
        if (auto text = read("font/font_metadata.json")) {
            json::Value root;
            std::string error;
            if (json::Value::Parse(*text, root, error) && root.IsObject()) {
                each_entry(root.Find("fonts"), "font_name",
                           [&](std::string_view key, const json::Value& item) {
                               if (!item.IsObject())
                                   return;
                               std::string name = item.Find("font_name")
                                                      ? item.Find("font_name")->StringOr(std::string(key))
                                                      : std::string(key);
                               if (name.empty())
                                   return;
                               if (theme_kind(name) != engine::FontKind::Bitmap)
                                   name = std::string(slot_of(name));
                               const auto format = item.Find("font_format")
                                                       ? item.Find("font_format")->StringOr("bitmap")
                                                       : std::string("bitmap");
                               face_def def;
                               if (format == "bitmap")
                                   def.format = face_format::bitmap;
                               else if (format == "msdf")
                                   def.format = face_format::msdf;
                               else if (format == "ttf" || format == "ttf_msdf" || format == "otf")
                                   def.format = face_format::truetype;
                               else
                                   return;
                               const auto str = [&](const char* k) {
                                   const auto* v = item.Find(k);
                                   return v ? v->StringOr("") : std::string();
                               };
                               def.file = str("font_file");
                               def.ascii_file = str("ascii_font_file");
                               def.unicode_prefix = str("unicode_file_prefix");
                               registration.push_back(name);
                               faces.insert_or_assign(name, std::move(def));
                           });
                each_entry(
                    root.Find("font_aliases"), "alias", [&](std::string_view key, const json::Value& item) {
                        std::string name = item.IsObject() && item.Find("alias")
                                               ? item.Find("alias")->StringOr(std::string(key))
                                               : std::string(key);
                        if (name.empty())
                            return;
                        if (theme_kind(name) != engine::FontKind::Bitmap)
                            name = std::string(slot_of(name));
                        alias_def a;
                        if (item.IsObject())
                            if (const auto* s = item.Find("font_scale_factor_override"); s && s->IsNumber())
                                a.scale_override = static_cast<float>(s->NumberOr());
                        const json::Value* refs =
                            item.IsObject() && item.Find("fonts") ? item.Find("fonts") : &item;
                        each_entry(
                            refs, "font_reference", [&](std::string_view ref_key, const json::Value& ref) {
                                font_ref r;
                                r.name = ref.IsString() ? ref.StringOrEmpty()
                                         : ref.Find("font_reference")
                                             ? ref.Find("font_reference")->StringOr(std::string(ref_key))
                                             : std::string(ref_key);
                                if (r.name.empty())
                                    return;
                                if (const auto* lang = ref.Find("font_language_code"))
                                    r.language = lang->StringOr("");
                                if (const auto* s = ref.Find("font_scale"); s && s->IsNumber())
                                    r.scale = static_cast<float>(s->NumberOr());
                                read_ranges(ref.Find("font_ranges"), "first", "last", r.ranges);
                                a.refs.push_back(std::move(r));
                            });
                        metrics m{0, 0};
                        for (auto& ref : a.refs) {
                            if (const auto slot = slot_of(ref.name); slot != ref.name)
                                ref.bound = std::string(slot);
                            if (!native_font(ref.slot()) && !aliases.contains(ref.slot()) &&
                                !faces.contains(ref.slot()))
                                ref.bound = "DefaultFont";
                            const auto slot = ref.slot();
                            auto f = faces.find(slot);
                            const bool bitmap =
                                f != faces.end()
                                    ? f->second.format == face_format::bitmap
                                    : native_font(slot) && slot != "SmoothFontLatin" && slot != "SmoothSmall" &&
                                      theme_kind(slot) == engine::FontKind::Bitmap;
                            if (bitmap && !aliases.contains(slot) && ref.scale > 0 && !ref.ranges.empty()) {
                                auto& s = scales[std::string(slot)];
                                s.base = std::clamp(ref.scale, .01f, 256.f);
                                for (const auto& r : ref.ranges)
                                    s.ranges.push_back({r, s.base});
                            }
                            const auto current = face_metrics(slot);
                            m.scale = std::max(m.scale, current.scale);
                            m.wrap_height = std::max(m.wrap_height, current.wrap_height);
                        }
                        if (m.scale == 0)
                            m = {};
                        if (a.scale_override > 0)
                            m.scale = std::clamp(a.scale_override, .01f, 256.f);
                        a.m = m;
                        registration.push_back(name);
                        aliases.insert_or_assign(name, std::move(a));
                    });
            }
        }
        if (auto text = read("font/emoticons.json")) {
            json::Value root;
            std::string error;
            if (json::Value::Parse(*text, root, error)) {
                const json::Value* list =
                    root.IsObject() && root.Find("emoticons") ? root.Find("emoticons") : &root;
                each_entry(list, "name", [&](std::string_view key, const json::Value& item) {
                    std::string name = item.IsObject() && item.Find("name")
                                           ? item.Find("name")->StringOr(std::string(key))
                                           : std::string(key);
                    const json::Value* code = item.IsObject() ? item.Find("code") : &item;
                    if (auto cp = json_unsigned(code, 0x10ffff); cp && !name.empty())
                        emoticons.insert_or_assign(name, static_cast<char32_t>(*cp));
                });
            }
        }
        pack_default = find("font/default8.png") || find("font/default8.tga");
    }
};

namespace {
struct format_state {
    std::uint32_t tint = 0;
    bool bold = false, italic = false, random = false, under = false, strike = false;
};

struct letter {
    char32_t code = 0;
    format_state format;
    face_glyph glyph;
    float width = 0, draw_width = 0;
    std::size_t begin = 0, end = 0;
    bool synthetic = false;
};

struct line {
    std::vector<letter> letters;
    float width = 0;
    std::size_t begin = 0;

    void add(const letter& l) {
        width += l.width;
        letters.push_back(l);
    }

    void pop() {
        width -= letters.back().width;
        letters.pop_back();
    }
};
}

font_system::font_system() : p(std::make_unique<impl>()) {
    p->read_metadata();
}

font_system::~font_system() = default;
font_system::font_system(font_system&&) noexcept = default;
font_system& font_system::operator=(font_system&&) noexcept = default;

void font_system::load(std::vector<std::filesystem::path> roots) {
    auto next = std::make_unique<impl>();
    next->roots = std::move(roots);
    next->locale = p->locale;
    next->fallback_dirs = p->fallback_dirs;
    next->read_metadata();
    p = std::move(next);
}

void font_system::set_fallback_directories(std::vector<std::filesystem::path> directories) {
    auto next = std::make_unique<impl>();
    next->roots = p->roots;
    next->locale = p->locale;
    next->fallback_dirs = std::move(directories);
    next->read_metadata();
    p = std::move(next);
}

void font_system::set_locale(std::string locale) {
    if (locale == p->locale)
        return;
    auto roots = p->roots;
    p->locale = std::move(locale);
    auto keep = p->locale;
    auto dirs = p->fallback_dirs;
    p = std::make_unique<impl>();
    p->fallback_dirs = std::move(dirs);
    p->roots = std::move(roots);
    p->locale = std::move(keep);
    p->read_metadata();
}

const std::string& font_system::locale() const noexcept {
    return p->locale;
}

const image* font_system::page(int index) const noexcept {
    return index >= 0 && static_cast<std::size_t>(index) < p->pages.size()
               ? p->pages[static_cast<std::size_t>(index)].get()
               : nullptr;
}

std::size_t font_system::page_count() const noexcept {
    return p->pages.size();
}

bool font_system::has_pack_fonts() const noexcept {
    return p->pack_default;
}

std::vector<std::string> font_system::faces() const {
    std::vector<std::string> out(NativeFonts.begin(), NativeFonts.end());
    for (const auto& name : p->registration)
        if (std::ranges::find(out, name) == out.end())
            out.push_back(name);
    return out;
}

std::string font_system::description() const {
    std::string out = p->pack_default               ? "Pack bitmap fonts"
                      : !p->unifont_table().empty() ? "GNU Unifont pages (no pack default8)"
                                                    : "Built-in fallback bitmap font";
    if (!p->noto().empty() && !p->smooth("font/smooth/smooth_00"))
        out += " · Noto Sans smooth fallback";
    for (auto kind : engine::kThemeFonts)
        if (p->theme_font(kind))
            out += std::string(" · ") + engine::ThemeFontFile(kind);
    if (!p->faces.empty() || !p->aliases.empty())
        out += " · " + std::to_string(p->faces.size()) + " faces, " + std::to_string(p->aliases.size()) +
               " aliases";
    return out;
}

float font_system::measure(std::string_view text, const text_style& style) const {
    auto s = style;
    s.wrap_width = 0;
    s.shadow = false;
    return layout_metrics(text, s).width;
}

text_layout font_system::layout(std::string_view text, const text_style& style) const {
    return layout_impl(text, style, true);
}

text_layout font_system::layout_metrics(std::string_view text, const text_style& style) const {
    // Bound memory and avoid caching rapidly changing edit-box input or long documents.
    if (style.editing || text.size() > 256 || style.font.size() > 128 || style.backup_font.size() > 128)
        return layout_impl(text, style, false);
    impl::MetricKey key{std::string(text), style.font, style.backup_font,
        {std::bit_cast<uint32_t>(style.size), std::bit_cast<uint32_t>(style.wrap_width),
         std::bit_cast<uint32_t>(style.line_padding), std::bit_cast<uint32_t>(style.max_height)},
        static_cast<uint8_t>((style.ignore_colors ? 1 : 0) | (style.show_symbol ? 2 : 0) |
                             (style.hide_hyphen ? 4 : 0))};
    auto& cache = p->metric_cache;
    if (const auto it = cache.find(key); it != cache.end())
        return it->second;
    auto result = layout_impl(text, style, false);
    // Large enough for a HUD and an open server form together (a too small cache thrashes).
    if (cache.size() >= 8192)
        cache.erase(cache.begin());
    cache.emplace(std::move(key), result);
    return result;
}

text_layout font_system::layout_impl(std::string_view text, const text_style& style, bool geometry) const {
    text_layout out;
    if ((text.empty() && !style.editing) || !(style.size > 0) || !std::isfinite(style.size))
        return out;
    if (text.size() > 65536)
        text = text.substr(0, 65536);
    const auto& m = *p;
    const std::string_view face = style.font;
    bool wide = false;

    struct source_code {
        char32_t source, mapped;
        std::size_t begin, end;
    };

    std::vector<source_code> codes;
    codes.reserve(std::min<std::size_t>(text.size(), 4096));
    {
        std::string_view input = text;
        const auto bytes = text.size();
        while (!input.empty()) {
            const auto begin = bytes - input.size();
            auto c = take_utf8(input);
            if (!c)
                break;
            if (*c >= 0xfffe) {
                if (!style.editing)
                    break;
                *c = 0xfffd;
            }
            if (!style.editing && *c == U':' && !m.emoticons.empty()) {
                const auto end = input.find(':');
                if (end != std::string_view::npos && end <= 128)
                    if (auto it = m.emoticons.find(input.substr(0, end)); it != m.emoticons.end()) {
                        *c = it->second;
                        input.remove_prefix(end + 1);
                    }
            }
            const char32_t mapped = m.remap(face, *c);
            if (mapped >= 0xfffe)
                break;
            codes.push_back({*c, mapped, begin, bytes - input.size()});
            if (mapped > 127 && mapped != 0xa0 && !icon_code(mapped) && !ascii_cell(mapped))
                wide = true;
        }
    }

    const auto make_letter = [&](char32_t source, char32_t mapped, format_state f) {
        letter l;
        l.code = mapped;
        l.format = f;
        l.glyph = m.resolve(face, style.backup_font, source, mapped, wide);
        const float w = combining_code(mapped) || mapped == U'\n'
                            ? 0.f
                            : std::clamp(l.glyph.advance, 0.f, 65536.f) + (f.bold ? 1.f : 0.f);
        l.width = w * l.glyph.scale * style.size;
        l.draw_width = w * style.size;
        return l;
    };
    const auto synthetic = [&](char32_t c, format_state f) {
        auto l = make_letter(c, m.remap(face, c), f);
        l.synthetic = true;
        return l;
    };

    std::vector<letter> letters;
    letters.reserve(codes.size());
    {
        format_state f{style.color};
        for (std::size_t i = 0; i < codes.size(); ++i) {
            const auto c = codes[i];
            if (!style.editing && c.mapped == 0xa7 && i + 1 < codes.size()) {
                auto shown = f;
                const char32_t code = codes[++i].mapped;
                bool known = true;
                if (code == U'r')
                    f = format_state{style.color};
                else if (code == U'l')
                    f.bold = true;
                else if (code == U'o')
                    f.italic = true;
                else if (code == U'k')
                    f.random = true;
                else if (style.ignore_colors && code == U'm')
                    f.strike = true;
                else if (style.ignore_colors && code == U'n')
                    f.under = true;
                else if (auto rgb = palette(code)) {
                    if (!style.ignore_colors)
                        f.tint = (f.tint & 0xff000000u) | *rgb;
                } else
                    known = false;
                if (!style.show_symbol)
                    continue;
                if (known)
                    shown.tint = (shown.tint & 0xffffffu) | ((shown.tint >> 25) << 24);
                auto l = make_letter(c.source, c.mapped, shown);
                l.begin = c.begin;
                l.end = c.end;
                letters.push_back(l);
                continue;
            }
            auto l = make_letter(c.source, c.mapped, f);
            l.begin = c.begin;
            l.end = c.end;
            letters.push_back(l);
        }
    }

    // A label sized by its own text is exactly as wide as it, and the widths summed in another
    // order differ in the last bits: without the slack such a label wraps and loses its end.
    const float limit = style.wrap_width > 0 ? style.wrap_width + 0.01f : std::numeric_limits<float>::infinity();
    std::vector<line> lines(1);
    for (std::size_t pos = 0; pos < letters.size();) {
        if (letters[pos].code == U'\n') {
            lines.emplace_back().begin = letters[pos].end;
            ++pos;
            continue;
        }
        const auto start = pos;
        while (pos < letters.size() && letters[pos].code == U' ')
            ++pos;
        const auto word = pos;
        float width = 0, spaces = 0;
        for (auto i = start; i < word; ++i)
            spaces += letters[i].width;
        while (pos < letters.size() && letters[pos].code != U' ' && letters[pos].code != U'\n')
            width += letters[pos++].width;
        if (!lines.back().letters.empty() && lines.back().width + spaces + width > limit && pos > word)
            lines.emplace_back().begin = letters[word].begin;
        else
            for (auto i = start; i < word; ++i)
                lines.back().add(letters[i]);
        for (auto i = word; i < pos;) {
            if (lines.back().width + width <= limit || pos - i == 1) {
                while (i < pos)
                    lines.back().add(letters[i++]);
                break;
            }
            const auto first = i;
            while (i < pos) {
                const auto hyphen = synthetic(U'-', letters[i].format);
                const float extra =
                    style.hide_hyphen || letters[i].code == U'-' || i + 1 == pos ? 0.f : hyphen.width;
                if (i > first && lines.back().width + letters[i].width + extra > limit)
                    break;
                lines.back().add(letters[i]);
                width -= letters[i].width;
                ++i;
            }
            if (i < pos) {
                if (!style.hide_hyphen && letters[i - 1].code != U'-') {
                    const auto hyphen = synthetic(U'-', letters[i - 1].format);
                    if (lines.back().width + hyphen.width <= limit)
                        lines.back().add(hyphen);
                }
                lines.emplace_back().begin = letters[i].begin;
            }
        }
    }

    const metrics fm = m.face_metrics(face);
    const float step = std::max(.01f, (fm.wrap_height + style.line_padding) * style.size);
    const float first = fm.first_line > 0 ? fm.first_line : (fm.scale - 1) * 4 + 8;
    const float box = std::max(.01f, (first + style.line_padding) * style.size);
    if (style.max_height > 0 && lines.size() > 1 && !style.editing) {
        std::size_t count = 1;
        while (count < lines.size() &&
               step * static_cast<float>(count) + std::min(step, box) <= style.max_height)
            ++count;
        if (count < lines.size()) {
            lines.resize(count);
            auto& last = lines.back();
            const auto dots = synthetic(U'.', last.letters.empty() ? format_state{style.color}
                                                                   : last.letters.back().format);
            if (!last.letters.empty())
                last.pop();
            while (!last.letters.empty() && last.width + 3 * dots.width > limit)
                last.pop();
            if (3 * dots.width <= limit)
                for (int i = 0; i < 3; ++i)
                    last.add(dots);
            out.ellipses = true;
        }
    }
    for (const auto& l : lines) {
        out.line_widths.push_back(l.width);
        out.width = std::max(out.width, std::ceil(l.width));
        std::string shown;
        for (const auto& letter : l.letters) {
            if (letter.synthetic)
                shown += letter.code == U'-' ? "-" : ".";
            else if (letter.end > letter.begin)
                shown.append(text.substr(letter.begin, letter.end - letter.begin));
        }
        out.lines.push_back(std::move(shown));
    }
    if (style.editing)
        out.width = std::max(out.width, 1.f);
    // A bitmap font's glyph cell is in the middle of its line (see Evaluator::FirstLineBox).
    const float rise = fm.first_line > 0 ? 0.f : std::max(0.f, (fm.wrap_height - first) * .5f) * style.size;
    out.line_step = step;
    out.first_line = box;
    out.height = box + step * static_cast<float>(lines.size() - 1) + 2 * rise;
    if (!geometry)
        return out;

    const float gui = style.gui_scale > 0 && std::isfinite(style.gui_scale) ? style.gui_scale : 1.f;
    const unsigned tick = static_cast<unsigned>(std::max(0.0, style.time) * 100.0);
    std::map<std::pair<int, float>, std::vector<face_glyph>> candidates;
    for (bool shadow : {true, false}) {
        if (shadow && !style.shadow)
            continue;
        unsigned ordinal = 0;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const auto& ln = lines[i];
            const float available = style.wrap_width > 0 ? style.wrap_width : out.width;
            float x = (available - ln.width) * (style.align == text_align::center  ? .5f
                                                : style.align == text_align::right ? 1.f
                                                                                   : 0.f);
            x = std::round(x * gui) / gui;
            const float y = static_cast<float>(i) * step + rise;
            edit_line* edit = nullptr;
            if (style.editing && !shadow) {
                edit = &out.edit_lines.emplace_back();
                edit->y = y;
                edit->height = box;
                edit->stops.push_back({ln.begin, x});
            }
            for (const auto& l : ln.letters) {
                auto g = l.glyph;
                const float scale = g.ink_scale * style.size;
                const bool random = l.format.random && !g.icon && l.code != U' ';
                if (random && wide)
                    g = m.resolve(face, style.backup_font, U'.', m.remap(face, U'.'), wide);
                bool skip =
                    l.code == U' ' || l.code == 0xa0 || l.code == 0 || g.w <= 0 || g.h <= 0 || g.page < 0;
                if (shadow && g.kind == glyph_kind::sdf)
                    skip = true;
                if (!skip) {
                    if (random && !wide) {
                        auto& list = candidates[{g.page, g.advance}];
                        if (list.empty())
                            for (char32_t code : Sheet) {
                                if (code == U' ' || (g.backend && (code < 33 || code > 126)))
                                    continue;
                                auto trial =
                                    m.resolve(face, style.backup_font, code, m.remap(face, code), wide);
                                if (trial.occupied && trial.w > 0 && trial.advance == g.advance &&
                                    trial.page == g.page)
                                    list.push_back(trial);
                            }
                        if (!list.empty()) {
                            unsigned seed = (ordinal + tick * 7919u) * 1664525u + 1013904223u;
                            seed = 1664525u * seed + 1013904223u;
                            g = list[(seed >> 8) % list.size()];
                        }
                    }
                    glyph_quad q;
                    q.dst = {g.x * scale, g.y * scale, g.w * scale, g.h * scale};
                    float yy = y;
                    if (g.kind == glyph_kind::sdf && !g.backend)
                        yy += (scale - 1) * -4.f;
                    float xx = x;
                    if (combining_code(l.code))
                        xx -= g.advance * scale;
                    const float delta = shadow ? (wide ? .5f : 1.f) * scale : 0.f;
                    q.dst.x += xx + delta;
                    q.dst.y += yy + delta;
                    q.color = g.icon ? (l.format.tint | 0xffffffu) : l.format.tint;
                    if (shadow)
                        q.color = shadow_tint(q.color);
                    q.src = g.uv;
                    q.page = g.page;
                    q.kind = g.kind;
                    q.italic = l.format.italic;
                    q.smooth = g.smooth_bitmap;
                    q.shadow = shadow;
                    out.quads.push_back(q);
                    if (l.format.bold) {
                        q.dst.x += (g.ascii ? 1.f : .5f) * scale;
                        out.quads.push_back(q);
                    }
                }
                ++ordinal;
                if (!shadow) {
                    for (auto [draw, offset] :
                         {std::pair{l.format.under, 8.f}, std::pair{l.format.strike, 4.f}}) {
                        if (!draw)
                            continue;
                        glyph_quad d;
                        d.dst = {x, y + offset * style.size, l.draw_width, style.size};
                        d.color = l.format.tint;
                        d.kind = glyph_kind::solid;
                        out.quads.push_back(d);
                    }
                }
                x += l.draw_width;
                if (l.format.bold && !l.glyph.ascii && !combining_code(l.code))
                    x -= .5f * style.size;
                if (edit)
                    edit->stops.push_back({l.end, x});
            }
        }
    }
    return out;
}

}
