#ifdef NDEBUG
#undef NDEBUG
#endif
#include <jsonui/text.hpp>
#include <cassert>
#include <filesystem>
#include <iostream>
#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <cmath>
int main() {
    jsonui::font_system font;
    jsonui::text_style style;
    style.wrap_width = 36;
    style.shadow = true;
    style.gui_scale = 2;
    for (const auto* text : {"Hello, Minecraft!", "First\nSecond", "\xc2\xa7" "lBold words", "   "}) {
        const auto drawn = font.layout(text, style);
        const auto metrics = font.layout_metrics(text, style);
        assert(drawn.width == metrics.width && drawn.height == metrics.height);
        assert(drawn.lines == metrics.lines && drawn.line_widths == metrics.line_widths);
        assert(metrics.quads.empty() && metrics.edit_lines.empty());
    }
    // Repeated metrics must match rendered layout across every metric-affecting style.
    for (int i = 0; i < 32; ++i) {
        style.size = 0.5f + (i % 3) * 0.5f;
        style.wrap_width = 16 + (i % 4) * 9;
        style.line_padding = i % 2;
        style.max_height = (i % 5) * 10;
        style.hide_hyphen = i & 1;
        style.ignore_colors = i & 2;
        style.show_symbol = i & 4;
        const auto rendered = font.layout("A very long label with \xc2\xa7" "lbold text", style);
        for (int repeat = 0; repeat < 3; ++repeat) {
            const auto cached = font.layout_metrics("A very long label with \xc2\xa7" "lbold text", style);
            assert(cached.width == rendered.width && cached.height == rendered.height);
            assert(cached.lines == rendered.lines && cached.line_widths == rendered.line_widths);
            assert(cached.ellipses == rendered.ellipses);
        }
    }
    // Center/right alignment use the measured line width, snapped at each GUI scale.
    style = {};
    style.editing = true;
    style.wrap_width = 80;
    for (const float scale : {1.f, 1.5f, 2.f, 3.f}) {
        style.gui_scale = scale;
        for (const auto align : {jsonui::text_align::left, jsonui::text_align::center, jsonui::text_align::right}) {
            style.align = align;
            const auto layout = font.layout("Test", style);
            const float factor = align == jsonui::text_align::left ? 0.f : align == jsonui::text_align::center ? .5f : 1.f;
            const float expected = std::round((80.f - layout.line_widths.front()) * factor * scale) / scale;
            assert(std::abs(layout.edit_lines.front().stops.front().x - expected) < .0001f);
        }
    }
    style = {};
    style.show_symbol = true;
    const auto symbols = font.layout_metrics("\xc2\xa7" "aText", style);
    assert(symbols.lines.size() == 1 && symbols.lines.front() == "\xc2\xa7" "Text");
    style = {};
    const auto fixture = std::getenv("JSONUI_TEST_THEME_FONT");
    if (!fixture) return 0;
    namespace fs = std::filesystem;
    const auto root = fs::temp_directory_path() / ("jsonui-theme-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    struct Cleanup { fs::path path; ~Cleanup() { std::error_code ec; fs::remove_all(path,ec); } } cleanup{root};
    fs::create_directories(root);
    for (const auto* file : {"MinecraftTen.ttf", "MinecraftSeven.ttf", "MinecraftFive-Regular.ttf"})
        fs::copy_file(fixture, root/file);
    font.set_fallback_directories({root});
    style.wrap_width = 0;
    style.shadow = false;
    for (const auto* name : {"MinecraftTen", "minecraft-ten", "MinecraftSeven", "MinecraftFive-Regular"}) {
        style.font = name;
        const auto text = font.layout("Hello",style);
        assert(text.width > 0 && !text.quads.empty());
        assert(std::ranges::all_of(text.quads, [](const auto& q) { return q.kind == jsonui::glyph_kind::coverage; }));
        assert(font.layout_metrics("Hello", style).width == text.width);
        for (const auto& q : text.quads)
            assert(q.dst.height <= text.first_line + .0001f);
    }
    assert(font.description().find("MinecraftTen.ttf") != std::string::npos);
    std::cout << "Runtime theme font resolution and metric parity passed\n";
}
