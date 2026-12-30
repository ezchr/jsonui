// Letter sheets with cells taller than wide, as their .json declares them.
#include <jsonui/text.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace jsonui;
namespace fs = std::filesystem;

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition))                                                                                    \
            throw std::runtime_error("line " + std::to_string(__LINE__) + ": " #condition);                  \
    } while (false)

namespace {
struct scratch_fonts {
    fs::path root =
        fs::temp_directory_path() /
        ("jsonui-tall-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    scratch_fonts() {
        fs::create_directories(root / "font");
    }

    ~scratch_fonts() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }

    // A sheet of 16 columns with 8 x 12 cells; the given cell gets ink in its left `width` columns.
    void sheet(const std::string& name, unsigned column, unsigned row, unsigned width) const {
        image out{128, 128, std::vector<std::uint8_t>(128 * 128 * 4)};
        for (unsigned y = row * 12 + 2; y < row * 12 + 11; ++y)
            for (unsigned x = column * 8; x < column * 8 + width; ++x)
                for (int i = 0; i < 4; ++i)
                    out.rgba[(y * 128 + x) * 4 + i] = 255;
        CHECK(save_png(root / "font" / name, out));
    }
};

const glyph_quad& quad(const text_layout& layout, std::size_t i) {
    CHECK(i < layout.quads.size());
    return layout.quads[i];
}

void tall_sheets() {
    const scratch_fonts fonts;
    fonts.sheet("default8.png", 1, 4, 5);   // 'A', cell 65
    fonts.sheet("default8_1.png", 0, 0, 3); // U+00E1, cell 160: the first of the second file
    std::ofstream(fonts.root / "font" / "default8.json")
        << R"({"ascii_character_height":12,"ascii_character_y_offset":-3})";
    font_system font;
    font.set_fallback_directories({fonts.root});
    font.load({fonts.root});
    const auto layout = font.layout("A\xc3\xa1", text_style{});

    // Each glyph is its whole 8 x 12 cell, drawn from 3 units above the line's 8 unit box
    // (wherever in the line the box is).
    const float box = (layout.height - layout.first_line) / 2;
    const auto& first = quad(layout, 0);
    CHECK(first.src.x == 8 && first.src.y == 48 && first.src.width == 8 && first.src.height == 12);
    CHECK(first.dst.x == 0 && first.dst.y == box - 3 && first.dst.width == 8 && first.dst.height == 12);
    const auto& second = quad(layout, 1);
    CHECK(second.src.x == 0 && second.src.y == 120 && second.src.height == 12);
    CHECK(second.dst.x == 6); // five columns of ink and one unit of space
    CHECK(layout.width == 10);

    const auto* page = font.page(first.page);
    CHECK(page && second.page == first.page);
    CHECK(page->pixel(8, 48 + 2)[3] == 255 && page->pixel(0, 120 + 2)[3] == 255);
}

// A pack's square sheet above the game's tall one: the game's .json is not about it.
void square_sheet_over_tall() {
    const scratch_fonts game, pack;
    game.sheet("default8.png", 1, 4, 5);
    std::ofstream(game.root / "font" / "default8.json")
        << R"({"ascii_character_height":12,"ascii_character_y_offset":-3})";
    image square{128, 128, std::vector<std::uint8_t>(128 * 128 * 4)};
    for (int y = 32; y < 39; ++y)
        for (int x = 8; x < 11; ++x)
            for (int i = 0; i < 4; ++i)
                square.rgba[(y * 128 + x) * 4 + i] = 255;
    CHECK(save_png(pack.root / "font" / "default8.png", square));
    font_system font;
    font.set_fallback_directories({game.root});
    font.load({pack.root, game.root});
    const auto layout = font.layout("A", text_style{});
    const auto& a = quad(layout, 0);
    CHECK(a.src.y == 32 && a.src.height == 8 && a.dst.height == 8);
    CHECK(layout.width == 4);
}
}

int main() {
    try {
        tall_sheets();
        square_sheet_over_tall();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    std::cout << "tall letter sheets read as declared\n";
}
