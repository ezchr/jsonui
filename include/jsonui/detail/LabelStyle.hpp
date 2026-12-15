#pragma once

#include <jsonui/text.hpp>
#include <jsonui/value.hpp>

#include <algorithm>
#include <cmath>

namespace jsonui::detail {

inline float label_number(const json::Value& props, const char* key, float fallback) {
    const auto* v = props.Find(key);
    if (v && v->IsBool())
        return v->BoolOr() ? 1.f : 0.f;
    if (!v || !v->IsNumber() || !std::isfinite(v->NumberOr()))
        return fallback;
    return static_cast<float>(std::clamp(v->NumberOr(), -1.0e6, 1.0e6));
}

inline bool label_flag(const json::Value& props, const char* key, bool fallback = false) {
    const auto* v = props.Find(key);
    if (!v)
        return fallback;
    if (v->IsBool())
        return v->BoolOr();
    if (v->IsNumber())
        return v->NumberOr() != 0;
    return fallback;
}

inline std::uint32_t label_color(const json::Value* color, float alpha = 1.f) {
    float c[4] = {1, 1, 1, 1};
    if (color && color->IsArray())
        for (std::size_t i = 0; i < 4 && i < color->ArrayOrEmpty().size(); ++i)
            c[i] = static_cast<float>(color->ArrayOrEmpty()[i].NumberOr(c[i]));
    else if (color && color->IsNumber())
        c[0] = c[1] = c[2] = static_cast<float>(color->NumberOr());
    return pack_color(c[0], c[1], c[2], c[3] * alpha);
}

// Text style for a label (or the label projecting an edit box) from its resolved properties.
inline text_style label_style(const json::Value& props) {
    text_style s;
    if (const auto* f = props.Find("font_type"); f && f->IsString() && !f->StringOrEmpty().empty())
        s.font = f->StringOrEmpty();
    if (const auto* f = props.Find("backup_font_type"); f && f->IsString())
        s.backup_font = f->StringOrEmpty();
    const auto* size = props.Find("font_size");
    const float factor = label_number(props, "font_scale_factor", 1.f);
    s.size = font_size_multiplier(size && size->IsString() ? size->StringOrEmpty() : "normal") *
             std::clamp(factor, 0.f, 64.f);
    s.line_padding = label_number(props, "line_padding", 0.f);
    if (const auto* a = props.Find("text_alignment"); a && a->IsString())
        s.align = a->StringOrEmpty() == "center"  ? text_align::center
                  : a->StringOrEmpty() == "right" ? text_align::right
                                                  : text_align::left;
    s.shadow = label_flag(props, "shadow");
    s.hide_hyphen = label_flag(props, "hide_hyphen");
    s.ignore_colors = label_flag(props, "ignore_color_codes") || label_flag(props, "ignore_formatting_codes");
    s.show_symbol = label_flag(props, "show_formatting_symbol");
    s.color = label_color(props.Find("color"));
    return s;
}

}
