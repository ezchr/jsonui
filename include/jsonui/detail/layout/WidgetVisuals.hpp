#pragma once

#include <string_view>

namespace jsonui::engine {
struct LNode;

namespace layout {

bool IsWidgetArtwork(const LNode& parent, std::string_view child);
void ApplyWidgetVisuals(LNode& node, bool hostPresentation = false);
}
}
