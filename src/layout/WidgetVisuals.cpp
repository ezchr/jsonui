#include "jsonui/detail/layout/WidgetVisuals.hpp"
#include "jsonui/detail/UiExpr.hpp"
#include "jsonui/detail/UiLayout.hpp"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <string_view>
#include <unordered_set>

namespace jsonui::engine::layout {
namespace {

bool state(const LNode& node, const char* key, bool fallback = false) {
    if (const auto* value = node.bag.Find(key))
        return Truthy(*value);
    return fallback;
}

void select_artwork(LNode& node, std::initializer_list<const char*> roles,
                    std::initializer_list<const char*> preference) {
    std::unordered_set<std::string> variants;
    for (const char* role : roles) {
        auto name = node.Str(role);
        if (!name.empty())
            variants.insert(std::move(name));
    }
    if (variants.empty())
        return;

    std::string chosen;
    for (const char* role : preference) {
        auto name = node.Str(role);
        if (name.empty())
            continue;
        const auto found = std::ranges::find_if(node.kids, [&](const auto& child) {
            return child->id == name && child->visible;
        });
        if (found != node.kids.end()) {
            chosen = std::move(name);
            break;
        }
    }

    if (chosen.empty())
        return;
    for (auto& child : node.kids) {
        if (variants.contains(child->id))
            child->paint = child->id == chosen;
    }
}

void button_artwork(LNode& node, bool hover, bool pressed) {
    const auto roles = {"default_control", "hover_control", "pressed_control", "locked_control",
                        "locked_hover_control"};
    if (!node.enabled) {
        if (hover)
            select_artwork(node, roles, {"locked_hover_control", "locked_control", "default_control"});
        else
            select_artwork(node, roles, {"locked_control", "default_control"});
    } else if (pressed) {
        select_artwork(node, roles, {"pressed_control", "hover_control", "default_control"});
    } else if (hover) {
        select_artwork(node, roles, {"hover_control", "default_control"});
    } else {
        select_artwork(node, roles, {"default_control"});
    }
}

void toggle_artwork(LNode& node, bool hover) {
    const bool checked = state(node, "#toggle_state", node.Bool("toggle_default_state", false));
    const auto roles = {"checked_control",
                        "unchecked_control",
                        "checked_hover_control",
                        "unchecked_hover_control",
                        "checked_locked_control",
                        "unchecked_locked_control",
                        "checked_locked_hover_control",
                        "unchecked_locked_hover_control"};
    if (checked) {
        if (!node.enabled && hover)
            select_artwork(node, roles,
                           {"checked_locked_hover_control", "checked_locked_control", "checked_control"});
        else if (!node.enabled)
            select_artwork(node, roles, {"checked_locked_control", "checked_control"});
        else if (hover)
            select_artwork(node, roles, {"checked_hover_control", "checked_control"});
        else
            select_artwork(node, roles, {"checked_control"});
    } else {
        if (!node.enabled && hover)
            select_artwork(
                node, roles,
                {"unchecked_locked_hover_control", "unchecked_locked_control", "unchecked_control"});
        else if (!node.enabled)
            select_artwork(node, roles, {"unchecked_locked_control", "unchecked_control"});
        else if (hover)
            select_artwork(node, roles, {"unchecked_hover_control", "unchecked_control"});
        else
            select_artwork(node, roles, {"unchecked_control"});
    }
}

LNode* named_descendant(LNode& node, std::string_view target) {
    if (target.empty())
        return nullptr;
    for (auto& child : node.kids) {
        if (child->id == target)
            return child.get();
        if (auto* found = named_descendant(*child, target))
            return found;
    }
    return nullptr;
}

void edit_text_artwork(LNode& node) {
    const auto textName = node.Str("text_control", "display_text");
    if (auto* label = named_descendant(node, textName); label && label->type == "label") {
        label->editableText = true;
        label->splitLongWords = node.Bool("constrain_to_rect", false);
        if (const auto* field = node.bag.Find("#property_field"); field && field->IsString()) {
            node.text = field->string;
            label->text = field->string;
            label->bag.Set("#text", *field);
        } else {
            node.text = label->text;
        }
    }
    if (auto* placeholder = named_descendant(node, node.Str("place_holder_control"))) {
        const bool show = node.text.empty() && !state(node, "#text_edit_selected");
        placeholder->visible = show;
        placeholder->bag.Set("#visible", json::Value(show));
        if (placeholder->type == "label" && state(node, "#hovered")) {
            const auto* color = node.Get("place_holder_text_hover_color");
            auto resolved = json::Value::MakeArray();
            if (color && color->IsArray() && (color->array.size() == 3 || color->array.size() == 4) &&
                std::ranges::all_of(color->array, &json::Value::IsNumber)) {
                resolved = *color;
                if (resolved.array.size() == 3)
                    resolved.Push(json::Value(1.0));
            } else {
                resolved.array.assign(4, json::Value(1.0));
            }
            placeholder->p.Set("color", resolved);
            placeholder->bag.Set("#color", std::move(resolved));
        }
    }
}
}

bool IsWidgetArtwork(const LNode& parent, std::string_view child) {
    if (parent.type != "button" && parent.type != "edit_box" && parent.type != "toggle" &&
        parent.type != "dropdown" && parent.type != "slider" && parent.type != "slider_box")
        return false;
    for (const auto* key :
         {"default_control", "hover_control", "pressed_control", "locked_control", "locked_hover_control",
          "checked_control", "unchecked_control", "checked_hover_control", "unchecked_hover_control",
          "checked_locked_control", "unchecked_locked_control", "checked_locked_hover_control",
          "unchecked_locked_hover_control", "background_control", "background_hover_control",
          "progress_control", "progress_hover_control"}) {
        if (parent.Str(key) == child)
            return true;
    }
    return false;
}

void ApplyWidgetVisuals(LNode& node) {
    const bool hover = state(node, "#hovered") || state(node, "#focused");
    const bool pressed = state(node, "#pressed");
    if (node.type == "button" || node.type == "edit_box")
        button_artwork(node, hover, pressed);
    else if (node.type == "toggle" || node.type == "dropdown")
        toggle_artwork(node, hover);

    else if (node.type == "slider") {
        const auto background = {"background_control", "background_hover_control"};
        const auto progress = {"progress_control", "progress_hover_control"};
        const auto bar = {"default_control", "hover_control"};
        if (hover && node.enabled) {
            select_artwork(node, background, {"background_hover_control", "background_control"});
            select_artwork(node, progress, {"progress_hover_control", "progress_control"});
            select_artwork(node, bar, {"hover_control", "default_control"});
        } else {
            select_artwork(node, background, {"background_control"});
            select_artwork(node, progress, {"progress_control"});
            select_artwork(node, bar, {"default_control"});
        }
        const auto thumb = node.Str("slider_box_control", "slider_box");
        for (auto& child : node.kids) {
            if (child->id == thumb || child->type == "slider_box") {
                child->bag.Set("#hovered", json::Value(hover));
                child->bag.Set("#pressed", json::Value(pressed));
            }
        }
    } else if (node.type == "slider_box") {
        button_artwork(node, hover, pressed);
    }

    if (node.type == "edit_box")
        edit_text_artwork(node);
    if (node.type == "dropdown") {
        const auto content = node.Str("dropdown_content_control", node.Str("dropdown_content"));
        const bool expanded = state(node, "#toggle_state", node.Bool("toggle_default_state", false));
        if (!content.empty()) {
            for (auto& child : node.kids) {
                if (child->id == content)
                    child->paint = expanded;
            }
        }
    }
    for (auto& child : node.kids)
        ApplyWidgetVisuals(*child);
}

}
