#pragma once

#include <array>
#include <jsonui/jsonui.hpp>
#include <vector>

namespace jsonui {
struct sprite_quad {
    rect destination;
    rect source;
};

std::vector<sprite_quad> sprite_geometry(const control& node, const texture_asset& texture);
}
