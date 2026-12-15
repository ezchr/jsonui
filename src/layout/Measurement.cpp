#include "jsonui/detail/LabelText.hpp"
#include "jsonui/detail/UiExpr.hpp"
#include "jsonui/detail/UiLayout.hpp"
#include "jsonui/detail/layout/Dimensions.hpp"
#include "jsonui/detail/layout/Evaluator.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <optional>
#include <unordered_map>

namespace jsonui::engine::layout {
void Evaluator::GridDimensions(const LNode& n, int& cols, int& rows) const {
    if (n.type == "grid_page_indicator") {
        cols = static_cast<int>(n.cyclePages);
        rows = 1;
        return;
    }
    cols = rows = n.src && n.src->gridTemplate ? 0 : 1;
    const auto dimension = [](const json::Value& v) {
        const double n = v.NumberOr(0);
        return std::isfinite(n) ? static_cast<int>(std::clamp(n, 0.0, 16384.0)) : 0;
    };
    if (const json::Value* d = n.Get("grid_dimensions"); d && d->IsArray()) {
        cols = d->array.empty() ? 0 : dimension(d->array[0]);
        rows = d->array.size() < 2 ? 0 : dimension(d->array[1]);
    }
    if (const json::Value* b = n.Get("grid_dimension_binding"); b) {
        json::Value v;
        if (b->IsArray())
            v = *b;
        else if (b->IsString())
            data.Global(b->string, v);
        if (v.IsArray() && v.array.size() >= 2) {
            cols = dimension(v.array[0]);
            rows = dimension(v.array[1]);
        }
    }
}

bool Evaluator::StackVertical(const LNode& n) {
    const json::Value* o = n.Get("orientation");
    return !(o && o->IsString() && o->string == "horizontal");
}

void Evaluator::SizeSpecs(LNode& n, Dim& w, Dim& h) const {
    const json::Value* size = n.Get("size");
    if (size && size->IsArray() && size->array.size() >= 2) {
        w = ParseDim(size->array[0]);
        h = ParseDim(size->array[1]);
    } else if (size && size->IsString()) {
        w = h = ParseDim(*size);
    }
    const bool fill = n.Bool("fill", false);
    if (w.empty() || h.empty()) {
        Term hundred{Term::Pct, 100, 1};
        Term def{Term::Default, 0, 1};

        const bool intrinsic = n.IsLabel();
        (void)fill;
        if (n.IsGrid())
            hundred.kind = Term::PctChildren;
        if (w.empty())
            w.push_back(intrinsic ? def : hundred);
        if (h.empty())
            h.push_back(intrinsic ? def : hundred);

        if (n.type == "stack_panel" && !size) {
            Dim& main = StackVertical(n) ? h : w;
            main = {Term{Term::PctChildren, 100, 1}};
        }
    }
}

void Evaluator::Intrinsic(LNode& n, float pw, const Dim& wd, float& iw, float& ih) {
    if (n.IsLabel()) {
        float scale = FontScale(n);
        const FontKind font = n.font;

        const std::string& plain = n.text;
        float wrap = kUnknown;
        DimContext c;
        c.parent = pw;
        float fixed = kUnknown;
        if (!wd.empty() && !UsesKind(wd, Term::Default) && !UsesKind(wd, Term::PctChildren) &&
            !UsesKind(wd, Term::PctChildrenMax) && !UsesKind(wd, Term::PctSibling)) {
            float t = kUnknown;
            if (EvalDim(wd, c, t))
                fixed = t;
        }
        if (Known(fixed))
            wrap = fixed;
        float maxW = kUnknown;
        if (const json::Value* m = n.Get("max_size"); m && m->IsArray() && m->array.size() >= 2) {
            float t = kUnknown;
            Dim md = ParseDim(m->array[0]);
            DimContext mc;
            mc.parent = pw;
            if (!md.empty() && !UsesKind(md, Term::Default) && EvalDim(md, mc, t) && t > 0)
                maxW = t;
        }
        if (!Known(wrap) && Known(maxW))
            wrap = maxW;
        const float line = LineHeight(scale, font);
        int lines = 1;
        float width = 0;
        std::string measured = plain;
        while (!measured.empty() && (measured.back() == ' ' || measured.back() == '\t'))
            measured.pop_back();
        LayoutText(measured, scale, font, wrap, lines, width, n.splitLongWords);
        iw = LabelDefaultWidth(width, font == FontKind::Bitmap);
        ih = static_cast<float>(lines) * line + (lines - 1) * static_cast<float>(n.Num("line_padding", 0));
        n.textLines = lines;
        n.textWidth = width;
        return;
    }
    if (n.IsImage()) {
        int tw = 0, th = 0;
        const std::string tex = n.Str("texture");
        if (!tex.empty()) {
            const auto fileSystem = texture_file_system(n.p);
            std::string key(fileSystem);
            key.push_back('\0');
            key.append(tex);
            const auto it = imageSizes.find(key);
            if (it != imageSizes.end()) {
                tw = it->second.first;
                th = it->second.second;
            } else {
                const auto asset =
                    services.textureAsset ? services.textureAsset(tex, fileSystem) : std::nullopt;
                const bool hasBase = services.textureBaseSize
                                         ? services.textureBaseSize(tex, tw, th)
                                         : asset && asset->metadata.baseW > 0 && asset->metadata.baseH > 0;
                if (hasBase) {
                    if (!services.textureBaseSize) {
                        tw = asset->metadata.baseW;
                        th = asset->metadata.baseH;
                    }
                } else if (services.textureSize) {
                    if (!services.textureSize(tex, tw, th))
                        tw = th = 0;
                } else {
                    tw = asset ? asset->width : 0;
                    th = asset ? asset->height : 0;
                }
                if (imageSizes.size() < 4096)
                    imageSizes.emplace(std::move(key), std::pair{tw, th});
            }
            if (tw > 0 && th > 0) {
                iw = static_cast<float>(tw);
                ih = static_cast<float>(th);
            }
        }
        if (const auto* base = n.Get("base_size"); base && base->IsArray() && base->array.size() == 2) {
            const float bw = static_cast<float>(base->array[0].NumberOr(0));
            const float bh = static_cast<float>(base->array[1].NumberOr(0));
            if (bw > 0 && bh > 0 && std::isfinite(bw) && std::isfinite(bh)) {
                iw = bw;
                ih = bh;
            }
        }
    }
}

float Evaluator::FontScale(const LNode& n) const {
    return LabelFontScale(n.p);
}

float Evaluator::Measure(const std::string& text, float scale, FontKind font) const {
    if (!services.textWidth)
        return 6.0f * static_cast<float>(text.size()) * scale;
    if (text.size() > 256 || widths.size() >= 4096)
        return services.textWidth(text, scale, font);
    WidthKey key{text, std::bit_cast<uint32_t>(scale), font};
    if (const auto it = widths.find(key); it != widths.end())
        return it->second;
    const float result = services.textWidth(text, scale, font);
    widths.emplace(std::move(key), result);
    return result;
}

float Evaluator::LineHeight(float scale, FontKind font) const {
    if (services.lineHeight)
        return services.lineHeight(scale, font);
    return DefaultLineHeight(font) * scale;
}

void Evaluator::LayoutText(const std::string& text, float scale, FontKind font, float wrapWidth, int& lines,
                           float& width, bool splitLongWords) const {
    lines = 1;
    width = 0;
    if (text.empty())
        return;
    const auto measure = [&](const std::string& s) {
        return Measure(s, scale, font);
    };
    const std::vector<std::string> wrapped =
        WrapLabelText(text, Known(wrapWidth) && wrapWidth > 0 ? wrapWidth : 0.0f, measure, splitLongWords);
    lines = std::max<int>(1, static_cast<int>(wrapped.size()));
    for (const std::string& l : wrapped)
        width = std::max(width, measure(l));
}

void Evaluator::ClampSize(const LNode& n, float pw, float ph, float& w, float& h, int onlyAxis) const {
    auto limit = [&](const char* key, bool isMax) {
        const json::Value* v = n.Get(key);
        if (!v || !v->IsArray() || v->array.size() < 2)
            return;
        for (int axis = 0; axis < 2; axis++) {
            if (onlyAxis >= 0 && axis != onlyAxis)
                continue;
            if (!Known(axis == 0 ? w : h))
                continue;
            const json::Value& e = v->array[static_cast<size_t>(axis)];
            if (e.IsString() && e.string == "default")
                continue;

            if (isMax &&
                ((e.IsNumber() && e.number == 0) || (e.IsString() && (e.string == "0" || e.string == "0px"))))
                continue;
            const Dim d = ParseDim(e);
            if (d.empty())
                continue;
            DimContext c;
            c.parent = axis == 0 ? pw : ph;
            c.parentX = w;
            c.parentY = h;
            c.sibling = n.measureInputs[axis == 0 ? 4 : 5];
            float value = 0;
            if (!EvalDim(d, c, value))
                continue;

            if (!std::isfinite(value))
                continue;
            value = std::max(0.0f, value);
            float& target = axis == 0 ? w : h;
            target = isMax ? std::min(target, value) : std::max(target, value);
        }
    };
    limit("max_size", true);
    limit("min_size", false);
}

void Evaluator::MeasureChildren(LNode& n, std::vector<LNode*>& live, float w, float h, bool isStack,
                                bool vertical, bool isGrid) {
    if (n.type == "grid_page_indicator" && n.cyclePages)
        w /= static_cast<float>(n.cyclePages);
    std::vector<LNode*> fixed, fills;
    fixed.reserve(live.size());
    for (LNode* k : live) {
        if (isStack) {
            Dim kw, kh;
            SizeSpecs(*k, kw, kh);
            if (UsesKind(vertical ? kh : kw, Term::Fill)) {
                fills.push_back(k);
                continue;
            }
        }
        Measure(*k, w, h, kUnknown, kUnknown, kUnknown, kUnknown);
        fixed.push_back(k);
    }
    float maxW = kUnknown, maxH = kUnknown;
    const auto allocateFill = [&]() {
        if (fills.empty())
            return false;
        float used = 0;
        bool pending = false;
        for (const LNode* k : fixed) {
            used += vertical ? k->h : k->w;
            pending |= vertical ? k->pendingH : k->pendingW;
        }
        const float total = vertical ? h : w;
        const float share = !pending && Known(total)
                                ? std::max(0.0f, total - used) / static_cast<float>(fills.size())
                                : kUnknown;
        bool progress = false;
        for (LNode* child : fills) {
            const bool oldW = child->pendingW, oldH = child->pendingH;
            Measure(*child, !vertical && pending ? kUnknown : w, vertical && pending ? kUnknown : h,
                    vertical ? kUnknown : share, vertical ? share : kUnknown,
                    child->needSibW ? maxW : kUnknown, child->needSibH ? maxH : kUnknown);
            progress |= (oldW && !child->pendingW) || (oldH && !child->pendingH);
        }
        return progress;
    };
    allocateFill();
    const auto readsSibling = [](const LNode* child) {
        return child->needSibW || child->needSibH;
    };
    const bool solveSiblings = std::ranges::any_of(live, readsSibling);
    if (solveSiblings) {
        for (const auto& child : n.kids)
            if (!child->visible)
                Measure(*child, w, h, kUnknown, kUnknown, kUnknown, kUnknown);
        // The two sibling maxima and the main-axis fill share are the only group dependencies.
        // Stop when a pass resolves no new axis, leaving cycles unresolved.
        for (int pass = 0; pass < 4; ++pass) {
            float width = 0, height = 0;
            bool pendingW = false, pendingH = false;
            for (const auto& child : n.kids) {
                if (!child->leadingSibW) {
                    pendingW |= child->pendingW;
                    width = std::max(width, child->w);
                }
                if (!child->leadingSibH) {
                    pendingH |= child->pendingH;
                    height = std::max(height, child->h);
                }
            }
            maxW = pendingW ? kUnknown : width;
            maxH = pendingH ? kUnknown : height;
            const auto update = [&](LNode& child) {
                if (!readsSibling(&child))
                    return false;
                const bool oldW = child.pendingW, oldH = child.pendingH;
                Measure(child, w, h, kUnknown, kUnknown, child.needSibW ? maxW : kUnknown,
                        child.needSibH ? maxH : kUnknown);
                return (oldW && !child.pendingW) || (oldH && !child.pendingH);
            };
            bool progress = false;
            for (LNode* child : fixed)
                progress |= update(*child);
            for (const auto& child : n.kids)
                if (!child->visible)
                    progress |= update(*child);
            progress |= allocateFill();
            if (!progress)
                break;
        }
    }
    const auto inherits = [](const LNode* child) {
        return child->Bool("inherit_max_sibling_width", false) ||
               child->Bool("inherit_max_sibling_height", false);
    };
    if (std::ranges::any_of(live, inherits)) {
        float width = 0, height = 0;
        // Snapshot the solved dimensions before any child inherits them.
        for (auto& child : n.kids) {
            if (!child->visible && !solveSiblings)
                Measure(*child, w, h, kUnknown, kUnknown, maxW, maxH);
            width = std::max(width, child->w);
            height = std::max(height, child->h);
        }
        for (LNode* child : live) {
            const float inheritedW = child->Bool("inherit_max_sibling_width", false) ? width : kUnknown;
            const float inheritedH = child->Bool("inherit_max_sibling_height", false) ? height : kUnknown;
            if ((Known(inheritedW) && inheritedW != child->w) ||
                (Known(inheritedH) && inheritedH != child->h)) {
                const auto [parentW, parentH, fillW, fillH, siblingW, siblingH, viewport, oldW, oldH] =
                    child->measureInputs;
                Measure(*child, parentW, parentH, fillW, fillH, siblingW, siblingH, false, inheritedW,
                        inheritedH);
            }
        }
    }
    (void)isGrid;
}

bool Evaluator::KnownAtFirst(const Dim& d, float parent, float fill, float sib, float intrinsic) const {
    DimContext c;
    c.parent = parent;
    c.fill = fill;
    c.sibling = sib;
    c.intrinsic = intrinsic;
    float v = 0;
    return EvalDim(d, c, v);
}

void Evaluator::GridShape(const LNode& n, const std::vector<LNode*>& live, float width, float height,
                          int& cols, int& rows) const {
    if (const auto fit = fittedGrids.find(&n); fit != fittedGrids.end()) {
        const auto count = static_cast<int>(fit->second.count);
        const bool vertical = GridVertical(n);
        cols = vertical ? 1 : count;
        rows = vertical ? count : 1;
        return;
    }
    GridDimensions(n, cols, rows);
    if (n.type == "grid_page_indicator")
        return;
    const std::string rescale = n.Str("grid_rescaling_type");
    if ((rescale != "horizontal" && rescale != "vertical") || live.empty())
        return;
    float itemW = 0, itemH = 0;
    for (const LNode* k : live) {
        itemW = std::max(itemW, k->w);
        itemH = std::max(itemH, k->h);
    }
    const int items = static_cast<int>(live.size());
    if (rescale == "horizontal") {
        if (itemW > 0 && Known(width) && width > 0)
            cols = static_cast<int>(std::clamp(std::floor((width + 0.01f) / itemW), 1.0f, 16384.0f));
        cols = std::max(cols, 1);
        rows = (items + cols - 1) / cols;
    } else {
        if (itemH > 0 && Known(height) && height > 0)
            rows = static_cast<int>(std::clamp(std::floor((height + 0.01f) / itemH), 1.0f, 16384.0f));
        rows = std::max(rows, 1);
        cols = (items + rows - 1) / rows;
    }
}

bool Evaluator::GridVertical(const LNode& grid) {
    const auto rescale = grid.Str("grid_rescaling_type");
    return rescale == "vertical" ||
           (rescale != "horizontal" && grid.Str("grid_fill_direction") == "vertical");
}

bool Evaluator::GridCell(const LNode& grid, const LNode& child, size_t index, int cols, int rows, size_t& col,
                         size_t& row) {
    if (cols == 0 || rows == 0)
        return false;
    if (child.pageIndicatorSlot >= 0) {
        col = static_cast<size_t>(child.pageIndicatorSlot);
        row = 0;
        return col < static_cast<size_t>(cols);
    }
    if (const auto* p = child.Get("grid_position"); p && p->IsArray() && p->array.size() >= 2) {
        const double c = p->array[0].NumberOr(-1), r = p->array[1].NumberOr(-1);

        if (!grid.Str("collection_name").empty() && grid.src && !grid.src->gridTemplate) {
            if (!std::isfinite(c) || !std::isfinite(r) || c < 0 || r < 0 || c >= cols || r >= 16384)
                return false;
            col = static_cast<size_t>(c);
            row = static_cast<size_t>(r);
            return true;
        }
        if (r < 0 || c < 0 || r >= rows || c >= cols || !std::isfinite(r) || !std::isfinite(c))
            return false;
        row = static_cast<size_t>(r);
        col = static_cast<size_t>(c);
    } else if (GridVertical(grid)) {
        row = index % static_cast<size_t>(rows);
        col = index / static_cast<size_t>(rows);
    } else {
        col = index % static_cast<size_t>(cols);
        row = index / static_cast<size_t>(cols);
    }
    return col < static_cast<size_t>(cols) && row < static_cast<size_t>(rows);
}

void Evaluator::GridMetrics(LNode& n, const std::vector<LNode*>& live, float availW, float availH,
                            std::vector<float>& colWidth, std::vector<float>& rowHeight) const {
    int cols = 1, rows = 1;
    GridShape(n, live, availW, availH, cols, rows);
    colWidth.assign(static_cast<size_t>(cols), 0);
    rowHeight.assign(static_cast<size_t>(rows), 0);
    if (const auto fit = fittedGrids.find(&n); fit != fittedGrids.end() && fit->second.count != 0) {
        const auto& cell = *n.kids[fit->second.first];
        std::ranges::fill(colWidth, cell.w);
        std::ranges::fill(rowHeight, cell.h);
        return;
    }
    float cellW = 0, cellH = 0;
    bool hasPositioned = false;
    for (size_t i = 0; i < live.size(); ++i) {
        size_t c, r;
        if (!GridCell(n, *live[i], i, cols, rows, c, r))
            continue;
        cellW = std::max(cellW, live[i]->w);
        cellH = std::max(cellH, live[i]->h);
        colWidth[c] = std::max(colWidth[c], live[i]->w);
        rowHeight[r] = std::max(rowHeight[r], live[i]->h);
        hasPositioned |= live[i]->Get("grid_position") != nullptr;
    }
    if (n.type == "grid_page_indicator" && cols > 0) {
        std::ranges::fill(colWidth, Known(availW) ? availW / static_cast<float>(cols) : cellW);
        return;
    }

    if (hasPositioned) {
        for (float& w : colWidth)
            if (w == 0)
                w = cellW;
        for (float& h : rowHeight)
            if (h == 0)
                h = cellH;
    }
}

void Evaluator::GridExtent(LNode& n, std::vector<LNode*>& live, float availW, float availH, float& w,
                           float& h) const {
    if (!n.Str("collection_name").empty() && n.src && !n.src->gridTemplate) {
        w = h = 0;
        for (const auto* child : live) {
            w = std::max(w, child->w);
            h = std::max(h, child->h);
        }
        return;
    }
    std::vector<float> colWidth, rowHeight;
    GridMetrics(n, live, availW, availH, colWidth, rowHeight);
    w = h = 0;
    for (float v : colWidth)
        w += v;
    for (float v : rowHeight)
        h += v;
}

void Evaluator::PlaceGrid(LNode& n, std::vector<LNode*>& live, float ax, float ay) {
    if (!n.Str("collection_name").empty() && n.src && !n.src->gridTemplate) {
        int cols = 1, rows = 1;
        GridDimensions(n, cols, rows);
        const float cellW = cols > 0 ? n.w / static_cast<float>(cols) : 0;
        const float cellH = rows > 0 ? n.h / static_cast<float>(rows) : 0;
        for (size_t i = 0; i < live.size(); ++i) {
            size_t col = 0, row = 0;
            auto& child = *live[i];
            if (!GridCell(n, child, i, cols, rows, col, row)) {
                child.visible = false;
                continue;
            }
            float ox = 0, oy = 0;
            Offset(child, n.w, n.h, ox, oy);
            child.x = static_cast<float>(col) * cellW + ox;
            child.y = static_cast<float>(row) * cellH + oy;
            Place(child, ax + child.x, ay + child.y);
        }
        return;
    }
    std::vector<float> colWidth, rowHeight;
    GridMetrics(n, live, n.w, n.h, colWidth, rowHeight);

    std::vector<float> x(colWidth.size() + 1, 0), y(rowHeight.size() + 1, 0);
    for (size_t c = 0; c < colWidth.size(); ++c)
        x[c + 1] = x[c] + colWidth[c];
    for (size_t r = 0; r < rowHeight.size(); ++r)
        y[r + 1] = y[r] + rowHeight[r];
    for (size_t i = 0; i < live.size(); ++i) {
        size_t c, r;
        if (!GridCell(n, *live[i], i, static_cast<int>(colWidth.size()), static_cast<int>(rowHeight.size()),
                      c, r)) {
            live[i]->visible = false;
            continue;
        }
        float ox = 0, oy = 0;
        Offset(*live[i], n.w, n.h, ox, oy);
        float cx = 0, cy = 0;
        if (n.Bool("use_child_anchors", false))
            AnchorPosition(*live[i], colWidth[c], rowHeight[r], cx, cy);
        live[i]->x = x[c] + cx + ox;
        live[i]->y = y[r] + cy + oy;
        Place(*live[i], ax + live[i]->x, ay + live[i]->y);
    }
}

void Evaluator::AnchorFraction(const std::string& name, float& fx, float& fy) {
    fx = fy = 0.5f;
    if (name.empty() || name == "center")
        return;
    if (name == "top_left") {
        fx = 0;
        fy = 0;
    } else if (name == "top_middle") {
        fx = 0.5f;
        fy = 0;
    } else if (name == "top_right") {
        fx = 1;
        fy = 0;
    } else if (name == "left_middle") {
        fx = 0;
        fy = 0.5f;
    } else if (name == "right_middle") {
        fx = 1;
        fy = 0.5f;
    } else if (name == "bottom_left") {
        fx = 0;
        fy = 1;
    } else if (name == "bottom_middle") {
        fx = 0.5f;
        fy = 1;
    } else if (name == "bottom_right") {
        fx = 1;
        fy = 1;
    }
}

void Evaluator::AnchorPosition(const LNode& k, float pw, float ph, float& x, float& y) const {
    float ffx, ffy, tfx, tfy;
    AnchorFraction(k.Str("anchor_from"), ffx, ffy);
    if (k.anchoredOffset) {
        tfx = ffx;
        tfy = ffy;
    } else {
        AnchorFraction(k.Str("anchor_to"), tfx, tfy);
    }
    x = pw * ffx - k.w * tfx;
    y = ph * ffy - k.h * tfy;
}

void Evaluator::Offset(const LNode& k, float pw, float ph, float& x, float& y) const {
    x = y = 0;
    const json::Value* o = k.Get("offset");
    if (o && o->IsArray() && o->array.size() >= 2) {
        for (int axis = 0; axis < 2; axis++) {
            const Dim d = ParseDim(o->array[static_cast<size_t>(axis)]);
            DimContext c;
            c.parent = axis == 0 ? pw : ph;
            c.parentX = k.w;
            c.parentY = k.h;
            float v = 0;
            if (EvalDim(d, c, v))
                (axis == 0 ? x : y) = v;
        }
    }
    if (k.anchoredOffset && k.anchoredOffset->relative) {
        float ax, ay;
        AnchorFraction(k.Str("anchor_from"), ax, ay);
        if (ax != .5f)
            x = (1.f - 2.f * ax) * k.anchoredOffset->fractions[0] * pw;
        if (ay != .5f)
            y = (1.f - 2.f * ay) * k.anchoredOffset->fractions[1] * ph;
    }
}

}
