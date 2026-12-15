#pragma once

#include "jsonui/detail/FontKind.hpp"
#include "jsonui/value.hpp"

#include <cmath>
#include <functional>
#include <string>
#include <vector>

namespace jsonui::engine {

inline float LabelFontScale(const json::Value& properties) {
    const auto* factor = properties.Find("font_scale_factor");
    const auto* size = properties.Find("font_size");
    const float scale = factor ? static_cast<float>(factor->NumberOr(1.0)) : 1.0f;
    if (size && size->IsString()) {
        if (size->string == "small")
            return scale * 0.5f;
        if (size->string == "large")
            return scale * 2.0f;
        if (size->string == "extra_large")
            return scale * 4.0f;
    }
    return scale;
}

inline FontKind LabelTextFont(const json::Value& properties,
                              const std::function<FontKind(FontKind)>& resolveFont) {
    const auto* type = properties.Find("font_type");
    const auto requested =
        FindFontKind(type && type->IsString() ? std::string_view(type->string) : std::string_view{});
    const auto resolve = [&](FontKind font) {
        return resolveFont ? resolveFont(font) : font;
    };
    const auto primary = resolve(requested.value_or(FontKind::Bitmap));
    if (requested && primary == *requested)
        return primary;
    if (const auto* backup = properties.Find("backup_font_type"); backup && backup->IsString())
        if (const auto font = FindFontKind(backup->string))
            return resolve(*font);
    return primary;
}

inline std::vector<std::string> WrapLabelParagraph(const std::string& paragraph, float wrapWidth,
                                                   const std::function<float(const std::string&)>& measure) {
    if (wrapWidth <= 0 || paragraph.find(' ') == std::string::npos || measure(paragraph) <= wrapWidth)
        return {paragraph};
    std::vector<std::string> out;
    std::string line;
    bool started = false;
    size_t i = 0;
    while (i <= paragraph.size()) {
        const size_t sp = paragraph.find(' ', i);
        const std::string word = paragraph.substr(i, sp == std::string::npos ? std::string::npos : sp - i);
        const std::string candidate = started ? line + " " + word : word;
        if (started && wrapWidth > 0 && !line.empty() && measure(candidate) > wrapWidth) {
            out.push_back(line);
            line = word;
        } else {
            line = candidate;
        }
        started = true;
        if (sp == std::string::npos)
            break;
        i = sp + 1;
    }
    out.push_back(line);
    return out;
}

inline std::vector<std::string> WrapLabelText(const std::string& text, float wrapWidth,
                                              const std::function<float(const std::string&)>& measure,
                                              bool splitLongWords = false) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t nl = text.find('\n', start);
        const std::string paragraph =
            text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        for (auto& line : WrapLabelParagraph(paragraph, wrapWidth, measure)) {
            if (!splitLongWords || wrapWidth <= 0 || measure(line) <= wrapWidth) {
                out.push_back(std::move(line));
                continue;
            }
            std::size_t first = 0;
            for (std::size_t at = 0; at < line.size();) {
                const auto previous = at++;
                while (at < line.size() && (static_cast<unsigned char>(line[at]) & 0xC0) == 0x80)
                    ++at;
                if (previous != first && measure(line.substr(first, at - first)) > wrapWidth) {
                    out.push_back(line.substr(first, previous - first));
                    first = previous;
                }
            }
            out.push_back(line.substr(first));
        }
        if (nl == std::string::npos)
            break;
        start = nl + 1;
    }
    return out;
}

inline float LabelDefaultWidth(float measured, bool bitmapFont) {
    if (measured <= 0)
        return 0;
    return std::ceil(measured) + (bitmapFont ? 1.0f : 0.0f);
}
}
