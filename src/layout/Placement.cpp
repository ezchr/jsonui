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
void Evaluator::Measure(LNode& n, float pw, float ph, float fillW, float fillH, float sibW, float sibH,
                        bool viewport, float inheritedW, float inheritedH) {
    const std::array inputs{pw, ph, fillW, fillH, sibW, sibH, viewport ? 1.0f : 0.0f, inheritedW, inheritedH};
    if (n.measured && std::equal(inputs.begin(), inputs.end(), n.measureInputs.begin(), [](float a, float b) {
            return a == b || (std::isnan(a) && std::isnan(b));
        }))
        return;
    n.measured = true;
    n.measureInputs = inputs;
    n.dependsW = n.dependsH = false;
    const bool isStack = n.type == "stack_panel";
    const bool isGrid = n.IsGrid();
    const auto fit = fittedGrids.find(&n);
    const bool fitted = fit != fittedGrids.end();

    Dim wd, hd;
    SizeSpecs(n, wd, hd);
    if (viewport) {
        wd = {{Term::Px, pw, 1}};
        hd = {{Term::Px, ph, 1}};
    }
    n.dependsW = UsesParent(wd) || UsesKind(wd, Term::Default);
    n.dependsH = UsesParent(hd) || UsesKind(hd, Term::Default);
    n.leadingSibW = !wd.empty() && wd.begin()->kind == Term::PctSibling;
    n.leadingSibH = !hd.empty() && hd.begin()->kind == Term::PctSibling;
    bool siblingLimitW = false, siblingLimitH = false;
    for (const auto* key : {"min_size", "max_size"}) {
        if (const auto* limit = n.Get(key); limit && limit->IsArray() && limit->array.size() >= 2) {
            siblingLimitW |= UsesKind(ParseDim(limit->array[0]), Term::PctSibling);
            siblingLimitH |= UsesKind(ParseDim(limit->array[1]), Term::PctSibling);
        }
    }
    n.needSibW = UsesKind(wd, Term::PctSibling) || siblingLimitW;
    n.needSibH = UsesKind(hd, Term::PctSibling) || siblingLimitH;
    const bool blockedW = siblingLimitW && !Known(sibW), blockedH = siblingLimitH && !Known(sibH);

    float intrinsicW = kUnknown, intrinsicH = kUnknown;
    Intrinsic(n, pw, wd, intrinsicW, intrinsicH);

    float w = kUnknown, h = kUnknown;
    auto resolve = [&]() {
        DimContext cw, ch;
        cw.parent = pw;
        ch.parent = ph;

        cw.parentX = ch.parentX = w;
        cw.parentY = ch.parentY = h;
        cw.fill = fillW;
        ch.fill = fillH;
        cw.sibling = sibW;
        ch.sibling = sibH;
        cw.intrinsic = intrinsicW;
        ch.intrinsic = intrinsicH;
        cw.defaultValue = fitted ? kUnknown : pw;
        ch.defaultValue = fitted ? kUnknown : ph;
        for (int pass = 0; pass < 2; ++pass) {
            cw.parentX = w;
            cw.parentY = h;
            if (!blockedW && !Known(w) && EvalDim(wd, cw, w) && !viewport)
                ClampSize(n, pw, ph, w, h, 0);
            ch.parentX = w;
            ch.parentY = h;
            if (!blockedH && !Known(h) && EvalDim(hd, ch, h) && !viewport)
                ClampSize(n, pw, ph, w, h, 1);
        }
    };
    resolve();

    if (!viewport)
        ClampSize(n, pw, ph, w, h);
    const bool wKnown0 = Known(w), hKnown0 = Known(h);
    const float w0 = w, h0 = h;

    const bool needsChildrenW = UsesKind(wd, Term::PctChildren) || UsesKind(wd, Term::PctChildrenMax);
    const bool needsChildrenH = UsesKind(hd, Term::PctChildren) || UsesKind(hd, Term::PctChildrenMax);

    if (fitted)
        FitGridChildren(n, fit->second, Known(inheritedW) ? inheritedW : w,
                        Known(inheritedH) ? inheritedH : h);
    std::vector<LNode*> live;
    for (auto& k : n.kids)
        if (k->visible)
            live.push_back(k.get());

    const bool vertical = isStack && StackVertical(n);
    MeasureChildren(n, live, w, h, isStack, vertical, isGrid);

    float sumW = 0, sumH = 0, maxW = 0, maxH = 0;
    if (isGrid) {
        const float gridW = n.type == "grid_page_indicator" || Known(w) ? w : n.w;
        GridExtent(n, live, gridW, Known(h) ? h : n.h, sumW, sumH);
        maxW = sumW;
        maxH = sumH;
    } else {

        std::vector<std::string> resting;
        if (n.type == "button" || n.type == "edit_box") {
            for (const char* key : {"hover_control", "pressed_control", "locked_control"})
                if (const std::string name = n.Str(key); !name.empty() && name != n.Str("default_control"))
                    resting.push_back(name);
        } else if (n.type == "toggle" || n.type == "dropdown") {
            for (const char* key : {"checked_control", "checked_hover_control", "unchecked_hover_control",
                                    "checked_locked_control", "unchecked_locked_control",
                                    "checked_locked_hover_control", "unchecked_locked_hover_control"})
                if (const std::string name = n.Str(key); !name.empty() && name != n.Str("unchecked_control"))
                    resting.push_back(name);
        }
        for (LNode* k : live) {
            if (std::ranges::find(resting, k->id) != resting.end())
                continue;
            maxW = std::max(maxW, k->w);
            maxH = std::max(maxH, k->h);
            sumW += k->w;
            sumH += k->h;
        }
    }
    {
        DimContext cw, ch;
        cw.parent = pw;
        ch.parent = ph;
        cw.parentX = ch.parentX = w;
        cw.parentY = ch.parentY = h;
        cw.fill = fillW;
        ch.fill = fillH;
        cw.sibling = sibW;
        ch.sibling = sibH;
        cw.intrinsic = intrinsicW;
        ch.intrinsic = intrinsicH;
        cw.defaultValue = fitted ? sumW : pw;
        ch.defaultValue = fitted ? sumH : ph;
        cw.childrenMax = maxW;
        ch.childrenMax = maxH;

        cw.children = isStack && vertical ? maxW : sumW;
        ch.children = isStack && !vertical ? maxH : sumH;
        for (int pass = 0; pass < 2; ++pass) {
            cw.parentX = w;
            cw.parentY = h;
            if (!blockedW && (!Known(w) || needsChildrenW)) {
                float t = kUnknown;
                if (EvalDim(wd, cw, t)) {
                    w = t;
                    if (!viewport)
                        ClampSize(n, pw, ph, w, h, 0);
                }
            }
            ch.parentX = w;
            ch.parentY = h;
            if (!blockedH && (!Known(h) || needsChildrenH)) {
                float t = kUnknown;
                if (EvalDim(hd, ch, t)) {
                    h = t;
                    if (!viewport)
                        ClampSize(n, pw, ph, w, h, 1);
                }
            }
        }
    }
    const bool inheritW = Known(w) && Known(inheritedW);
    const bool inheritH = Known(h) && Known(inheritedH);
    if (!viewport) {
        ClampSize(n, pw, ph, w, h);
        if (inheritW)
            w = inheritedW;
        if (inheritH)
            h = inheritedH;

        if (!blockedH && !inheritH && UsesKind(hd, Term::PctX) && !UsesKind(wd, Term::PctY) &&
            !needsChildrenH) {
            DimContext c;
            c.parent = ph;
            c.parentX = w;
            c.parentY = h;
            c.fill = fillH;
            c.sibling = sibH;
            c.intrinsic = intrinsicH;
            c.defaultValue = ph;
            float t = kUnknown;
            if (EvalDim(hd, c, t)) {
                h = t;
                ClampSize(n, pw, ph, w, h, 1);
            }
        } else if (!blockedW && !inheritW && UsesKind(wd, Term::PctY) && !UsesKind(hd, Term::PctX) &&
                   !needsChildrenW) {
            DimContext c;
            c.parent = pw;
            c.parentX = w;
            c.parentY = h;
            c.fill = fillW;
            c.sibling = sibW;
            c.intrinsic = intrinsicW;
            c.defaultValue = pw;
            float t = kUnknown;
            if (EvalDim(wd, c, t)) {
                w = t;
                ClampSize(n, pw, ph, w, h, 0);
            }
        }
    }
    n.pendingW = !std::isfinite(w);
    n.pendingH = !std::isfinite(h);
    n.w = std::isfinite(w) ? std::max(0.0f, w) : 0.0f;
    n.h = std::isfinite(h) ? std::max(0.0f, h) : 0.0f;

    {
        bool redo = false;
        for (LNode* k : live)
            if ((k->dependsW && Known(w) && (!wKnown0 || w0 != n.w)) ||
                (k->dependsH && Known(h) && (!hKnown0 || h0 != n.h)))
                redo = true;
        if (redo)
            MeasureChildren(n, live, Known(w) ? n.w : kUnknown, Known(h) ? n.h : kUnknown, isStack, vertical,
                            isGrid);
    }
}

void Evaluator::Place(LNode& n, float ax, float ay) {
    n.ax = ax;
    n.ay = ay;
    if (n.IsLabel())
        WrapFinal(n);
    std::vector<LNode*> live;
    for (auto& k : n.kids)
        if (k->visible)
            live.push_back(k.get());
    if (n.type == "stack_panel") {
        const bool vertical = StackVertical(n);
        if (n.Bool("use_priority", false)) {
            const float available = vertical ? n.h : n.w;
            float required = 0;
            for (const LNode* k : live)
                if (k->Str("priority_rule") != "show_when_controls_are_hidden")
                    required += vertical ? k->h : k->w;
            if (required <= available) {
                for (LNode* k : live)
                    if (k->Str("priority_rule") == "show_when_controls_are_hidden")
                        k->visible = false;
            } else if (available > 0) {
                auto ordered = live;
                std::stable_sort(ordered.begin(), ordered.end(), [](const LNode* a, const LNode* b) {
                    return a->Num("priority", 0) < b->Num("priority", 0);
                });
                float remaining = available;
                for (LNode* k : ordered) {
                    const float extent = vertical ? k->h : k->w;
                    if (k->Num("priority", 0) <= 0 || extent <= remaining)
                        remaining -= extent;
                    else
                        k->visible = false;
                }
            }
            std::erase_if(live, [](const LNode* k) {
                return !k->visible;
            });
        }
        const bool childAnchors = n.Bool("use_child_anchors", false);
        float cursor = 0;
        for (LNode* k : live) {
            float ox = 0, oy = 0;
            Offset(*k, n.w, n.h, ox, oy);
            if (vertical) {
                float cx = 0, cy = 0;
                if (childAnchors)
                    AnchorPosition(*k, n.w, n.h, cx, cy);
                k->x = cx + ox;
                k->y = cursor + oy;
                cursor += k->h;
            } else {
                float cx = 0, cy = 0;
                if (childAnchors)
                    AnchorPosition(*k, n.w, n.h, cx, cy);
                k->x = cursor + ox;
                k->y = cy + oy;
                cursor += k->w;
            }
            Place(*k, ax + k->x, ay + k->y);
        }
    } else if (n.IsGrid()) {
        PlaceGrid(n, live, ax, ay);
    } else {
        for (LNode* k : live) {
            float ox = 0, oy = 0;
            Offset(*k, n.w, n.h, ox, oy);
            float cx = 0, cy = 0;
            AnchorPosition(*k, n.w, n.h, cx, cy);
            k->x = cx + ox;
            k->y = cy + oy;
            Place(*k, ax + k->x, ay + k->y);
        }
    }
}

void Evaluator::LayoutTooltips(LNode& root, float width, float height) {
    if (!hasTooltips)
        return;

    struct Trigger {
        LNode* node;
        bool active;
    };

    std::vector<Trigger> triggers;
    std::unordered_map<LNode*, LNode*> parents;
    const auto visit = [](const auto& self, LNode& node, LNode* parent, bool visible,
                          const auto& callback) -> void {
        visible = visible && node.visible && node.paint;
        callback(node, parent, visible);
        for (auto& child : node.kids)
            self(self, *child, &node, visible, callback);
    };
    visit(visit, root, nullptr, true, [&](LNode& node, LNode* parent, bool visible) {
        parents.emplace(&node, parent);
        if (node.type == "tooltip_trigger") {
            const auto state = [&](const char* name) {
                const auto* value = node.bag.Find(name);
                return value && Truthy(*value);
            };
            triggers.push_back({&node, visible && node.enabled && (state("#hovered") || state("#focused"))});
        }
    });

    const auto find = [&](LNode& trigger, const char* property) -> LNode* {
        const auto name = trigger.Str(property);
        if (name.empty())
            return nullptr;
        const auto search = [&](const auto& self, LNode& node, const LNode* skip) -> LNode* {
            if (&node == skip)
                return nullptr;
            if (node.id == name)
                return &node;
            for (auto& child : node.kids)
                if (auto* found = self(self, *child, skip))
                    return found;
            return nullptr;
        };
        LNode* visited = nullptr;
        for (auto* scope = &trigger; scope; scope = parents.at(scope)) {
            if (auto* found = search(search, *scope, visited))
                return found;
            visited = scope;
        }
        return nullptr;
    };
    const auto measure = [&] {
        Measure(root, width, height, kUnknown, kUnknown, kUnknown, kUnknown, true);
    };
    const auto setVisible = [&](LNode& node, bool visible) {
        if (node.visible == visible)
            return;
        node.visible = visible;
        for (auto* ancestor = parents.at(&node); ancestor; ancestor = parents.at(ancestor))
            ancestor->measured = false;
    };

    struct Popup {
        std::string top, bottom, area;
    };

    std::vector<Popup> active;
    std::unordered_set<std::string> popups;
    std::unordered_set<std::string> visible;
    for (const auto& trigger : triggers) {
        auto* top = find(*trigger.node, "tooltip_top_content_control");
        auto* bottom = find(*trigger.node, "tooltip_bottom_content_control");
        if (top)
            popups.insert(top->instanceKey);
        if (bottom)
            popups.insert(bottom->instanceKey);
        if (trigger.active && top)
            if (auto* area = find(*trigger.node, "tooltip_area")) {
                active.push_back(
                    {top->instanceKey, bottom ? bottom->instanceKey : std::string{}, area->instanceKey});
                visible.insert(top->instanceKey);
            }
    }

    for (const auto& [node, parent] : parents)
        if (popups.contains(node->instanceKey))
            setVisible(*node, visible.contains(node->instanceKey));

    if (!active.empty()) {
        measure();
        // The provisional layout may fit new grid cells or hide lower-priority controls.
        // Use instance keys through measurement and restore the authored visibility after the probe.
        std::unordered_set<std::string> before;
        visit(visit, root, nullptr, true, [&](LNode& node, LNode*, bool) {
            if (node.visible)
                before.insert(node.instanceKey);
        });
        Place(root, 0, 0);
        FitScrollbars(root, true);
        std::unordered_map<std::string_view, float> topEdges;
        parents.clear();
        visit(visit, root, nullptr, true, [&](LNode& node, LNode* parent, bool placed) {
            parents.emplace(&node, parent);
            if (placed)
                topEdges.emplace(node.instanceKey, node.ay);
        });
        visible.clear();
        for (const auto& popup : active) {
            const auto top = topEdges.find(popup.top), area = topEdges.find(popup.area);
            if (top == topEdges.end())
                continue;
            if (area != topEdges.end() && top->second >= area->second)
                visible.insert(popup.top);
            else if (!popup.bottom.empty())
                visible.insert(popup.bottom);
        }
        for (const auto& [node, parent] : parents) {
            if (popups.contains(node->instanceKey))
                setVisible(*node, visible.contains(node->instanceKey));
            else if (!node->visible && before.contains(node->instanceKey))
                node->visible = true;
        }
    }
    measure();
}

namespace {
struct ScrollControls {
    LNode* viewport = nullptr;
    LNode* content = nullptr;
    LNode* track = nullptr;
    LNode* thumb = nullptr;
    LNode* panel = nullptr;
    bool trackVisible = false;
};

ScrollControls FindScrollControls(LNode& scroll) {
    const auto viewportName =
        scroll.Str("scroll_view_port", scroll.Str("scrolling_view_port", "scrolling_view_port"));
    const auto contentName =
        scroll.Str("scroll_content", scroll.Str("scrolling_content", "scrolling_content"));
    const auto trackName = scroll.Str("scrollbar_track", "scrollbar_track");
    const auto thumbName = scroll.Str("scrollbar_box", "scrollbar_box");
    const auto panelName = scroll.Str("scroll_box_and_track_panel");
    ScrollControls controls;
    LNode* fallbackTrack = nullptr;
    LNode* fallbackThumb = nullptr;
    const auto find = [&](const auto& self, LNode& parent, bool visible) -> void {
        for (auto& child : parent.kids) {
            if (child->type == "scroll_view")
                continue;
            const bool childVisible = visible && child->visible;
            if (!controls.viewport && childVisible && child->id == viewportName)
                controls.viewport = child.get();
            if (!controls.content && childVisible && child->id == contentName)
                controls.content = child.get();
            if (!controls.track && child->id == trackName) {
                controls.track = child.get();
                controls.trackVisible = childVisible;
            }
            if (!controls.thumb && child->id == thumbName)
                controls.thumb = child.get();
            if (!controls.panel && !panelName.empty() && child->id == panelName)
                controls.panel = child.get();
            if (!fallbackTrack && childVisible && child->type == "scroll_track")
                fallbackTrack = child.get();
            if (!fallbackThumb && childVisible && child->type == "scrollbar_box")
                fallbackThumb = child.get();
            self(self, *child, childVisible);
        }
    };
    find(find, scroll, true);
    if (!controls.track) {
        controls.track = fallbackTrack;
        controls.trackVisible = fallbackTrack != nullptr;
    }
    if (!controls.thumb)
        controls.thumb = fallbackThumb;
    return controls;
}

bool ScrollFlag(const LNode& node, const char* name) {
    const auto* flag = node.p.Find(name);
    return flag && flag->BoolOr(flag->Integer().value_or(0) != 0);
}

void ApplyScrollbarAlpha(LNode& thumb, float alpha) {
    const auto apply = [&](const auto& self, LNode& child, float inherited) -> void {
        child.ApplyAlpha(inherited);
        for (auto& descendant : child.kids)
            self(self, *descendant, child.descendantAlpha);
    };
    for (auto& child : thumb.kids) {
        child->localAlpha = alpha;
        apply(apply, *child, thumb.descendantAlpha);
    }
}
}

void Evaluator::ResolveScrollbarVisibility(LNode& root, float width, float height) {
    std::unordered_map<LNode*, LNode*> parents;
    std::vector<LNode*> scrolls;
    const auto discover = [&](const auto& self, LNode& node, LNode* parent) -> void {
        parents.emplace(&node, parent);
        if (node.type == "scroll_view" &&
            (ScrollFlag(node, "touch_mode") || !node.Str("scroll_box_and_track_panel").empty()))
            scrolls.push_back(&node);
        for (auto& child : node.kids)
            self(self, *child, &node);
    };
    discover(discover, root, nullptr);
    const auto setVisible = [&](LNode& panel, bool visible) {
        if (panel.visible == visible)
            return;
        panel.visible = visible;
        for (auto* parent = parents.at(&panel); parent; parent = parents.at(parent))
            parent->measured = false;
        Measure(root, width, height, kUnknown, kUnknown, kUnknown, kUnknown, true);
    };
    for (auto* scroll : scrolls) {
        bool visible = true;
        for (auto* parent = scroll; parent; parent = parents.at(parent))
            visible &= parent->visible;
        if (!visible)
            continue;
        const auto controls = FindScrollControls(*scroll);
        const auto* viewport = controls.viewport;
        const auto* content = controls.content;
        auto* thumb = controls.thumb;
        auto* panel = controls.panel;
        if (thumb && ScrollFlag(*scroll, "touch_mode") && services.scrollStates) {
            if (const auto state = services.scrollStates->find(scroll->instanceKey);
                state != services.scrollStates->end() && state->second.thumbFade)
                setVisible(*thumb, state->second.thumbFade->alpha > 0.f);
        }
        if (!viewport || !content || !controls.track || !thumb || !panel)
            continue;
        const auto draggable = thumb->Str("draggable");
        const bool horizontal = draggable == "horizontal";
        const bool directional = horizontal || draggable == "vertical";
        const float viewportLength = horizontal ? viewport->w : viewport->h;
        if (directional)
            setVisible(*panel, false);
        const float contentLength = horizontal ? content->w : content->h;
        const bool fits = directional && contentLength <= viewportLength;
        scroll->scrollbarFits = fits;
        setVisible(*panel, !fits || ScrollFlag(*scroll, "scrollbar_always_visible"));
    }
}

void Evaluator::FitScrollbars(LNode& node, bool provisional) {
    if (!node.visible)
        return;
    if (node.type == "scroll_view") {
        const auto [viewport, linkedContent, track, thumb, panel, trackVisible] = FindScrollControls(node);
        if (viewport && viewport->enabled)
            node.wheelViewport = viewport;
        if (track && trackVisible && track->enabled)
            node.wheelTrack = track;
        const bool horizontal = thumb && thumb->Str("draggable") == "horizontal";
        const auto length = [horizontal](const LNode& child) {
            return horizontal ? child.w : child.h;
        };
        const auto start = [horizontal](const LNode& child) {
            return horizontal ? child.ax : child.ay;
        };
        if (viewport && length(*viewport) > 0) {
            const float viewportLength = length(*viewport);
            float contentLength = 0;
            std::vector<LNode*> content;

            if (linkedContent) {
                contentLength = length(*linkedContent);
                content.push_back(linkedContent);
            }
            if (content.empty()) {
                for (auto& child : viewport->kids) {
                    if (child->visible && child.get() != track && child.get() != thumb) {
                        contentLength =
                            std::max(contentLength, start(*child) + length(*child) - start(*viewport));
                        content.push_back(child.get());
                    }
                }
            }
            const float range = std::max(0.f, contentLength - viewportLength);
            ScrollState scroll;
            if (services.scrollStates) {
                if (const auto it = services.scrollStates->find(node.instanceKey);
                    it != services.scrollStates->end())
                    scroll = it->second;
            }
            float requested = services.scrollOffset;
            if (services.scrollOffsets) {
                const auto it = services.scrollOffsets->find(node.instanceKey);
                if (it != services.scrollOffsets->end())
                    requested = it->second;
            }
            if (!std::isfinite(requested))
                requested = 0;
            const auto* force = node.bag.Find("#force_scroll_to_end");
            const bool forceRequested = force && force->BoolOr(false);
            const bool linkedScroll = track && thumb && !content.empty();
            if (thumb && ScrollFlag(node, "touch_mode"))
                node.touchScrollbar = !thumb->kids.empty();
            if (!node.touchScrollbar)
                scroll.thumbFade.reset();
            const auto* gesture = node.bag.Find("#gesture_control_enabled");
            const bool gestureEnabled =
                gesture ? gesture->BoolOr(false) : ScrollFlag(node, "gesture_control_enabled");
            const auto* allow = node.p.Find("allow_scroll_even_when_content_fits");
            const bool allowFit = !allow || allow->BoolOr(allow->Integer().value_or(1) != 0);
            node.scrollGesture = linkedScroll;
            node.scrollGestureMotion =
                gestureEnabled && (allowFit || (linkedContent && linkedContent->h > viewport->h));
            if (linkedScroll) {
                const bool jumpOnResize = ScrollFlag(node, "jump_to_bottom_on_update");
                if ((jumpOnResize && range != scroll.range) || (forceRequested && !scroll.forceRequested)) {
                    scroll.offset = range;
                    scroll.elastic = false;
                }
                if (forceRequested && !provisional)
                    node.bag.Set("#force_scroll_to_end", json::Value(false));
                scroll.forceRequested = forceRequested;
            }
            const float overscroll = scroll.elastic ? viewportLength * .25f : 0.f;
            const float offset =
                std::clamp(scroll.offset.value_or(requested), -overscroll, range + overscroll);
            if (scroll.offset)
                scroll.offset = offset;
            scroll.range = range;
            // Bedrock retains the full offset and publishes motion and scroll-end status in eighths of a UI
            // unit.
            const float positionedOffset = static_cast<float>(std::trunc(double(offset) * 8.) / 8.);
            if (linkedScroll && positionedOffset != scroll.positionedOffset) {
                scroll.status.atEnd = offset >= range;
                const float bottom = linkedContent ? linkedContent->h - viewport->h : range;
                scroll.status.hitBottom |= offset >= bottom;
            }
            if (linkedScroll)
                scroll.status.hitBottom |= scroll.bottomRequested;
            scroll.bottomRequested = false;
            scroll.positionedOffset = positionedOffset;
            if (node.scrollbarFits && panel) {
                scroll.status.barVisible = panel->visible;
                scroll.status.hitBottom |= *node.scrollbarFits;
            }
            if (scroll.thumbFade && thumb) {
                scroll.thumbFade->hasArtwork = *node.touchScrollbar;
                scroll.status.barVisible = scroll.thumbFade->alpha > 0.f;
                if (!provisional)
                    ApplyScrollbarAlpha(*thumb, scroll.thumbFade->alpha);
            }
            if (!provisional) {
                node.scrollState = scroll;
                node.bag.Set("#scrolled_to_end", json::Value(scroll.status.atEnd));
                node.bag.Set("#scrollbar_hit_bottom", json::Value(scroll.status.hitBottom));
                if (scroll.status.barVisible)
                    node.bag.Set("#scroll_bar_visible", json::Value(*scroll.status.barVisible));
            }
            node.scrollOffset = offset;
            node.scrollRange = range;
            node.scrollHorizontal = horizontal;
            node.scrollViewportLength = viewportLength;
            viewport->p.Set("clips_children", json::Value(true));
            for (auto* child : content) {
                child->scrollContent = true;
                const bool movesHorizontally = child->Str("draggable") == "horizontal";
                Place(*child, child->ax - (movesHorizontally ? positionedOffset : 0.f),
                      child->ay - (movesHorizontally ? 0.f : positionedOffset));
            }

            if (track && thumb && length(*track) > 0 && (horizontal ? thumb->h : thumb->w) > 0) {
                const float trackLength = length(*track);
                const float fraction =
                    contentLength > viewportLength ? std::max(.1f, viewportLength / contentLength) : 1.f;
                const float thumbLength = std::min(trackLength, std::ceil(trackLength * fraction));
                const float travel = trackLength - thumbLength;
                const float thumbOffset = range > 0 ? positionedOffset / range * travel : 0.f;
                const float width = horizontal ? thumbLength : thumb->w;
                const float height = horizontal ? thumb->h : thumbLength;
                const float x = horizontal ? track->ax + thumbOffset : thumb->ax;
                const float y = horizontal ? thumb->ay : track->ay + thumbOffset;
                Measure(*thumb, width, height, kUnknown, kUnknown, kUnknown, kUnknown, true);
                Place(*thumb, x, y);
                thumb->scrollHorizontal = horizontal;
                thumb->scrollViewportLength = viewportLength;
                thumb->scrollTrackX = horizontal ? track->ax : std::min(track->ax, x);
                thumb->scrollTrackTop = horizontal ? std::min(track->ay, y) : track->ay;
                thumb->scrollTrackWidth =
                    horizontal ? trackLength
                               : std::max(track->ax + track->w, x + width) - thumb->scrollTrackX;
                thumb->scrollTrackHeight =
                    horizontal ? std::max(track->ay + track->h, y + height) - thumb->scrollTrackTop
                               : trackLength;
                thumb->scrollMax = range;
            }
        }
    }
    for (auto& child : node.kids)
        FitScrollbars(*child, provisional);
}
}
