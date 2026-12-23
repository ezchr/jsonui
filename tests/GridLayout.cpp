#include <jsonui/jsonui.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <unordered_set>

using namespace jsonui;
namespace fs = std::filesystem;

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            std::cerr << "line " << __LINE__ << ": " #condition "\n";                                        \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

namespace {
const control& find(const frame& scene, std::string_view name, int index = -2) {
    const auto it = std::ranges::find_if(scene.controls, [&](const auto& node) {
        return node.id == name && (index == -2 || node.index == index);
    });
    if (it == scene.controls.end())
        throw std::runtime_error("missing control: " + std::string(name));
    return *it;
}

std::vector<std::string> paths(const frame& scene, std::string_view name) {
    std::vector<std::string> result;
    for (const auto& node : scene.controls)
        if (node.id == name)
            result.push_back(node.path);
    return result;
}
}

int main() {
    context ctx;
    const extent view{320, 180};
    value gridDocument;
    std::string gridError;
    CHECK(value::Parse(R"json({
        "namespace":"samples",
        "tile":{"type":"image","size":[11,7],"texture":"textures/probe"},
        "variable_tile@samples.tile":{"bindings":[{"binding_type":"collection","binding_collection_name":"cells",
            "binding_name":"#cell_size","binding_name_override":"#size"}],"controls":[{"caption":{"type":"label",
            "text":"#label","localize":false,"bindings":[{"binding_type":"view","source_control_name":"pitch_page",
                "source_property_name":"#caption","target_property_name":"#label","resolve_ancestor_scope":true}]}}]},
        "fixed":{"type":"grid","grid_item_template":"samples.tile","size":["default","default"],
            "grid_dimensions":[2,2],"grid_dimension_binding":"#dimensions",
            "bindings":[{"binding_name":"#panel_dimensions","binding_name_override":"#dimensions"}]},
        "empty":{"type":"grid","grid_item_template":"samples.tile"},
        "vertical":{"type":"grid","grid_rescaling_type":"vertical","grid_fill_direction":"horizontal",
            "maximum_grid_items":5,"grid_item_template":"samples.tile","size":["default",17]},
        "horizontal":{"type":"grid","grid_rescaling_type":"horizontal","grid_fill_direction":"vertical",
            "maximum_grid_items":5,"grid_item_template":"samples.tile","size":[24,"default"]},
        "shared_template_grid":{"type":"grid","collection_name":"cells","grid_rescaling_type":"horizontal",
            "grid_item_template":"tile","factory":{"name":"rows","control_name":"samples.tile"},
            "bindings":[{"binding_name":"#row_count","binding_name_override":"#collection_length"},
                        {"binding_name":"(#row_count - 1)","binding_name_override":"#maximum_grid_items"}]},
        "shared_template_page":{"type":"screen","controls":[{"grid@samples.shared_template_grid":{}}]},
        "fixed_page":{"type":"screen","controls":[{"grid@samples.fixed":{}}]},
        "empty_page":{"type":"screen","controls":[{"grid@samples.empty":{}}]},
        "vertical_page":{"type":"screen","controls":[{"grid@samples.vertical":{}}]},
        "horizontal_page":{"type":"screen","controls":[{"grid@samples.horizontal":{}}]},
        "single_page":{"type":"screen","controls":[{"grid@samples.horizontal":{"maximum_grid_items":1}}]},
        "float_limit_page":{"type":"screen","controls":[{"grid@samples.horizontal":{"maximum_grid_items":5.0}}]},
        "fit":{"type":"grid","grid_dimensions":[7,4],"grid_fill_direction":"horizontal",
            "grid_item_template":"samples.tile","size":["100%","default"]},
        "fit_page":{"type":"screen","controls":[{"grid@samples.fit":{}}]},
        "column_page":{"type":"screen","controls":[{"grid@samples.fit":{
            "grid_fill_direction":"vertical","size":["default","100%"]}}]},
        "collection_page":{"type":"screen","controls":[{"grid@samples.fit":{
            "collection_name":"cells","grid_fill_direction":"vertical","size":["default","100%"]}}]},
        "pitch_page":{"type":"screen","property_bag":{"#caption":"Sample tile"},"controls":[{"grid@samples.fit":{
            "collection_name":"cells","grid_item_template":"samples.variable_tile"}}]}
    })json",
                       gridDocument, gridError));
    auto fixed = ctx.create_document(gridDocument, "samples.fixed_page");
    const auto tiles = [](const frame& frame) {
        std::vector<rect> positions;
        const auto origin = find(frame, "grid").bounds;
        for (const auto& cell : frame.controls) {
            if (cell.id == "tile")
                positions.push_back({cell.bounds.x - origin.x, cell.bounds.y - origin.y, cell.bounds.width,
                                     cell.bounds.height});
        }
        return positions;
    };
    CHECK(tiles(fixed.layout(view)).size() == 4);
    auto shared = ctx.create_document(gridDocument, "samples.shared_template_page");
    shared.set_collection("cells", std::vector<bindings>(3));
    shared.set("#row_count", value(3));
    const auto& sharedFrame = shared.layout(view);
    CHECK(tiles(sharedFrame).size() == 2);
    CHECK(find(sharedFrame, "tile", 0).collection == "cells");
    CHECK(find(sharedFrame, "tile", 1).collection == "cells");
    const auto setDimensions = [&](int columns, int rows) {
        auto pair = value::MakeArray();
        pair.As<value::Array>() = {value(columns), value(rows)};
        fixed.set("#panel_dimensions", std::move(pair));
    };
    setDimensions(1, 3);
    const auto bound = tiles(fixed.layout(view));
    CHECK(bound.size() == 3 && bound[2].x == 0 && bound[2].y == 14);
    setDimensions(0, 3);
    CHECK(tiles(fixed.layout(view)).empty());
    setDimensions(3, 0);
    CHECK(tiles(fixed.layout(view)).empty());
    setDimensions(3, 1);
    CHECK(tiles(fixed.layout(view)).size() == 3);
    auto empty = ctx.create_document(gridDocument, "samples.empty_page");
    CHECK(tiles(empty.layout(view)).empty());
    auto columnMajor = ctx.create_document(gridDocument, "samples.vertical_page");
    const auto columns = tiles(columnMajor.layout(view));
    CHECK(columns.size() == 5 && columns[1].x == 0 && columns[1].y == 7 && columns[4].x == 22);
    auto rowMajor = ctx.create_document(gridDocument, "samples.horizontal_page");
    const auto rows = tiles(rowMajor.layout(view));
    // 2 columns of 11 in 24: 1 left over on each side.
    CHECK(rows.size() == 5 && rows[0].x == 1 && rows[1].x == 12 && rows[1].y == 0 && rows[4].y == 14);
    auto oneOfTwo = ctx.create_document(gridDocument, "samples.single_page");
    const auto single = tiles(oneOfTwo.layout(view));
    CHECK(single.size() == 1 && single[0].x == 1); // the empty column still counts
    auto floatLimit = ctx.create_document(gridDocument, "samples.float_limit_page");
    CHECK(tiles(floatLimit.layout(view)).empty());
    auto fit = ctx.create_document(gridDocument, "samples.fit_page");
    const auto& wide = fit.layout({37, 26});
    const auto fittedRow = tiles(wide);
    CHECK(fittedRow.size() == 3 && fittedRow[2].x == 22 && fittedRow[2].y == 0);
    CHECK(find(wide, "grid").bounds.height == 7);
    const auto originalPaths = paths(wide, "tile");
    const auto& narrow = fit.layout({21, 26});
    CHECK(tiles(narrow).size() == 1 && paths(narrow, "tile").front() == originalPaths.front());
    CHECK(paths(fit.layout({37, 26}), "tile") == originalPaths);
    auto fitColumn = ctx.create_document(gridDocument, "samples.column_page");
    const auto& tall = fitColumn.layout({37, 26});
    const auto fittedColumn = tiles(tall);
    CHECK(fittedColumn.size() == 3 && fittedColumn[2].x == 0 && fittedColumn[2].y == 14);
    CHECK(find(tall, "grid").bounds.width == 11);
    auto fitCollection = ctx.create_document(gridDocument, "samples.collection_page");
    fitCollection.set_collection("cells", std::vector<bindings>(2));
    const auto& limited = fitCollection.layout({37, 26});
    CHECK(tiles(limited).size() == 2 && find(limited, "tile", 1).collection == "cells");
    CHECK(tiles(fitCollection.layout({37, 8})).size() == 1);
    fitCollection.set_collection("cells", {});
    CHECK(tiles(fitCollection.layout({37, 26})).empty());
    auto pitch = ctx.create_document(gridDocument, "samples.pitch_page");
    value wideCell;
    CHECK(value::Parse("[17,7]", wideCell, gridError));
    pitch.set_collection("cells", {{}, {{"#cell_size", wideCell}}, {}});
    const auto& pitchFrame = pitch.layout({37, 26});
    const auto origin = find(pitchFrame, "grid").bounds.x;
    CHECK(find(pitchFrame, "variable_tile", 1).bounds.width == 17);
    CHECK(find(pitchFrame, "variable_tile", 2).bounds.x - origin == 22);
    CHECK(find(pitchFrame, "caption", 2).text == "Sample tile");

    std::cout << "Grid placement checks passed\n";
}
