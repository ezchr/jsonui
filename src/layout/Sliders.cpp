#include "jsonui/detail/Slider.hpp"
#include "jsonui/detail/layout/Evaluator.hpp"

#include <algorithm>

namespace jsonui::engine::layout {

void Evaluator::FitSliders(LNode& node) {
    if (!node.visible)
        return;
    if (node.type == "slider") {
        const auto steps = ::jsonui::detail::slider_steps(node.p, node.bag);
        const auto fraction = static_cast<float>(
            ::jsonui::detail::slider_fraction(::jsonui::detail::slider_value(node.bag), steps));
        const auto thumbName = node.Str("slider_box_control", "slider_box");
        auto thumb = std::ranges::find_if(node.kids, [&](const auto& child) {
            return child->visible && child->id == thumbName;
        });
        if (thumb == node.kids.end()) {
            thumb = std::ranges::find_if(node.kids, [](const auto& child) {
                return child->visible && child->type == "slider_box";
            });
        }
        auto* box = thumb == node.kids.end() ? nullptr : thumb->get();
        node.sliderVertical = node.Str("slider_direction", "horizontal") == "vertical";
        const bool vertical = node.sliderVertical;
        const float origin = vertical ? node.ay : node.ax;
        const float length = std::max(0.f, vertical ? node.h : node.w);
        const float thumbLength = box ? std::clamp(vertical ? box->h : box->w, 0.f, length) : 0.f;
        node.sliderStart = origin + thumbLength * .5f;
        node.sliderEnd = origin + length - thumbLength * .5f;
        const auto center = std::lerp(node.sliderStart, node.sliderEnd, fraction);
        if (box) {
            const float position = center - thumbLength * .5f;
            Place(*box, vertical ? box->ax : position, vertical ? position : box->ay);
            node.sliderThumb = {box->ax, box->ay, box->w, box->h};
        }

        const auto progress = node.Str("progress_control", "slider_progress");
        const auto hoverProgress = node.Str("progress_hover_control", "slider_progress_hover");
        for (auto& child : node.kids) {
            if (child->id != progress && child->id != hoverProgress)
                continue;
            const float dimension = vertical ? child->h : child->w;
            const float start = vertical ? child->ay : child->ax;
            const float shown = std::clamp(center - start, 0.f, dimension);
            child->progressClip = shown;
            child->progressVertical = vertical;
        }
    }
    for (auto& child : node.kids)
        FitSliders(*child);
}

}
