#pragma once

#include <jsonui/frame.hpp>
#include <jsonui/image.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace jsonui {

enum class text_align : std::uint8_t { left, center, right };

// Packs straight RGBA floats into 0xAABBGGRR.
std::uint32_t pack_color(float r, float g, float b, float a = 1.f) noexcept;

struct text_style {
    // font_type: "default", "unicode", "rune", "smooth", "MinecraftTen", a font_metadata face or alias.
    std::string font = "default";
    std::string backup_font;
    float size = 1;         // named font_size multiplier × font_scale_factor
    float wrap_width = 0;   // GUI units, 0 disables wrapping
    float line_padding = 0; // GUI units added to every line step
    float max_height = 0;   // > 0 truncates extra lines with an ellipsis
    text_align align = text_align::left;
    bool shadow = false;
    std::uint32_t color = 0xffffffffu; // 0xAABBGGRR
    bool ignore_colors = false;        // ignore § colour codes
    bool show_symbol = false;          // show formatting codes
    bool hide_hyphen = false;          // no hyphen when breaking long words
    bool editing = false;              // edit-box projection: literal text, insertion stops
    float gui_scale = 1;               // physical pixels per GUI unit (alignment snapping)
    double time = 0;                   // seconds, drives obfuscated (§k) glyphs
};

enum class glyph_kind : std::uint8_t { bitmap, sdf, coverage, solid };

struct glyph_quad {
    rect dst;      // GUI units, relative to the layout origin
    rect src;      // texels within the page
    int page = -1; // font_system::page index, -1 for solid fills
    std::uint32_t color = 0xffffffffu;
    glyph_kind kind = glyph_kind::bitmap;
    bool italic = false;
    bool smooth = false; // bitmap sheet with cells larger than 8 texels (filtered at odd GUI scales)
    bool shadow = false;
};

struct edit_stop {
    std::size_t byte = 0; // UTF-8 offset in the laid-out text
    float x = 0;
};

struct edit_line {
    float y = 0, height = 0;
    std::vector<edit_stop> stops;
};

struct text_layout {
    float width = 0, height = 0;
    float line_step = 0, first_line = 0;
    std::vector<float> line_widths;
    std::vector<std::string> lines;
    std::vector<glyph_quad> quads;
    std::vector<edit_line> edit_lines;
    bool ellipses = false;
};

float font_size_multiplier(std::string_view font_size) noexcept;

// Bedrock font repository: font/font_metadata.json faces and aliases, font/emoticons.json,
// bitmap sheets (font/default8, font/ascii_sga, font/glyph_XX, font/notfound), smooth MSDF pages
// (font/smooth/smooth_XX + .fontdata + remapping.dat) and TrueType/OpenType files.
// Without pack fonts a built-in public-domain 8x8 face stands in for the bitmap sheets.
class font_system {
  public:
    font_system();
    ~font_system();
    font_system(font_system&&) noexcept;
    font_system& operator=(font_system&&) noexcept;

    // Pack roots, highest priority first (resource pack directories containing font/).
    void load(std::vector<std::filesystem::path> roots);
    // Directories holding the fallback fonts (unifont.hex, NotoSans.ttf). Defaults to the
    // JSONUI_FONT_DIR environment variable, then the bundled assets/fonts directory.
    // Fallbacks mirror the game's own sources: Bedrock's glyph_XX pages are GNU Unifont and its
    // smooth font is Noto Sans; pack files always take priority.
    void set_fallback_directories(std::vector<std::filesystem::path> directories);
    void set_locale(std::string locale);
    const std::string& locale() const noexcept;

    text_layout layout(std::string_view text, const text_style& style) const;
    // Identical line wrapping/metrics, without generating render quads or edit stops.
    text_layout layout_metrics(std::string_view text, const text_style& style) const;
    float measure(std::string_view text, const text_style& style) const;

    const image* page(int index) const noexcept;
    std::size_t page_count() const noexcept;
    // True when the default bitmap sheet came from a pack rather than the built-in fallback.
    bool has_pack_fonts() const noexcept;
    std::vector<std::string> faces() const;
    std::string description() const;

  private:
    text_layout layout_impl(std::string_view text, const text_style& style, bool geometry) const;
    struct impl;
    std::unique_ptr<impl> p;
};

}
