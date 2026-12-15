#pragma once

#include <array>
#include <jsonui/jsonui.hpp>
#include <vector>

namespace jsonui {
struct sprite_quad {
    rect destination;
    // Texture-space texels after clamping the quad's endpoints to the texture.
    // A signed span maps from the origin to origin + span.
    rect source;
};

std::vector<sprite_quad> sprite_geometry(const control& node, const texture_asset& texture);
// Snap ordinary image destinations to device pixels before clipping, then return logical coordinates.
std::vector<sprite_quad> sprite_geometry(const control& node, const texture_asset& texture, float gui_scale);
}
