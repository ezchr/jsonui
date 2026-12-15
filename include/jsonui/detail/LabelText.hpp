#pragma once

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

namespace jsonui::engine {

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
                                              bool breakLongWords = false) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t nl = text.find('\n', start);
        const std::string paragraph =
            text.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        for (std::string& line : WrapLabelParagraph(paragraph, wrapWidth, measure)) {
            if (breakLongWords && wrapWidth > 0 && measure(line) > wrapWidth) {
                std::size_t begin = 0, previous = 0;
                for (std::size_t end = 1; end <= line.size(); ++end) {
                    if (end < line.size() && (static_cast<unsigned char>(line[end]) & 0xc0) == 0x80)
                        continue;
                    if (previous > begin && measure(line.substr(begin, end - begin)) > wrapWidth) {
                        out.push_back(line.substr(begin, previous - begin));
                        begin = previous;
                    }
                    previous = end;
                }
                line.erase(0, begin);
            }
            out.push_back(std::move(line));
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
    (void)bitmapFont;
    return std::ceil(measured);
}
}
