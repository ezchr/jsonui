#pragma once
#include "jsonui/value.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace jsonui::engine {
struct AsepriteFrame {
    int x = 0, y = 0, w = 0, h = 0;
    double seconds = 0;
};

struct AsepriteAnimation {
    std::vector<AsepriteFrame> frames;
    double duration = 0;
    int sheetWidth = 0, sheetHeight = 0;

    const AsepriteFrame* Sample(double time, bool loop = true) const {
        return SampleMilliseconds(std::max(time, 0.0) * 1000, loop);
    }

    const AsepriteFrame* SampleMilliseconds(double milliseconds, bool loop = true) const {
        const double total = std::round(duration * 1000);
        if (frames.empty() || total <= 0 || !std::isfinite(milliseconds))
            return nullptr;
        milliseconds = std::trunc(milliseconds);
        if (loop)
            milliseconds = std::fmod(milliseconds, total);
        else if (milliseconds >= total)
            return &frames.back();
        for (const auto& frame : frames) {
            const double length = std::round(frame.seconds * 1000);
            if (milliseconds < length)
                return &frame;
            milliseconds -= length;
        }
        return &frames.back();
    }
};

struct TextureSidecar {
    bool present = false;
    bool nine = false;
    float slice[4] = {0, 0, 0, 0};
    int baseW = 0, baseH = 0;
    std::shared_ptr<const AsepriteAnimation> animation;
    std::array<float, 2> authoredUvExtent{};
};

inline bool ReadNineSliceMargins(const json::Value* value, std::span<float, 4> slice) {
    if (!value)
        return false;
    const auto margin = [](const json::Value& part) {
        const auto result = static_cast<float>(part.IsBool() ? part.BoolOr() : part.NumberOr(0));
        return std::isfinite(result) ? result : 0.f;
    };
    if (value->IsNumber() || value->IsBool()) {
        std::ranges::fill(slice, margin(*value));
    } else if (value->IsArray() && value->ArrayOrEmpty().size() == 4) {
        for (std::size_t i = 0; i < slice.size(); ++i)
            slice[i] = margin(value->ArrayOrEmpty()[i]);
    } else
        return false;
    return true;
}

inline TextureSidecar ParseTextureSidecar(const json::Value& value) {
    TextureSidecar out;
    if (!value.IsObject())
        return out;
    out.present = true;
    const auto* meta = value.Find("meta");
    const auto* frames = value.Find("frames");
    if (meta && !meta->IsNull()) {
        const auto* image = meta->Find("image");
        const auto* size = meta->Find("size");
        const auto readInt = [](const json::Value* entry) -> std::optional<int> {
            const auto* v = entry ? entry->GetIf<std::int64_t>() : nullptr;
            if (v && *v >= std::numeric_limits<int>::min() && *v <= std::numeric_limits<int>::max())
                return static_cast<int>(*v);
            return std::nullopt;
        };
        const auto width = readInt(size ? size->Find("w") : nullptr);
        const auto height = readInt(size ? size->Find("h") : nullptr);
        if (!image || !image->IsString() || !width || !height || !frames || !frames->IsArray() ||
            frames->ArrayOrEmpty().size() > 16384)
            return out;

        auto animation = std::make_shared<AsepriteAnimation>();
        animation->sheetWidth = *width;
        animation->sheetHeight = *height;
        for (const auto& entry : frames->ArrayOrEmpty()) {
            const auto* frame = entry.Find("frame");
            const auto milliseconds = readInt(entry.Find("duration"));
            const auto x = readInt(frame ? frame->Find("x") : nullptr);
            const auto y = readInt(frame ? frame->Find("y") : nullptr);
            if (!milliseconds || *milliseconds <= 0 || !x || *x < 0 || !y || *y < 0)
                return out;
            AsepriteFrame f{*x, *y, readInt(frame->Find("w")).value_or(0),
                            readInt(frame->Find("h")).value_or(0), *milliseconds / 1000.0};
            animation->frames.push_back(f);
            animation->duration += f.seconds;
        }
        out.animation = std::move(animation);
    } else {
        out.nine = ReadNineSliceMargins(value.Find("nineslice_size"), out.slice);
        if (const auto* size = value.Find("base_size"); size && size->IsArray() && size->ArrayOrEmpty().size() >= 2) {
            auto dim = [](double v) {
                return std::isfinite(v) && v > 0 && v <= 1048576 ? static_cast<int>(v) : 0;
            };
            for (std::size_t axis = 0; axis < 2; ++axis) {
                const auto& component = size->ArrayOrEmpty()[axis];
                const auto extent =
                    static_cast<float>(component.IsBool() ? component.BoolOr() : component.NumberOr(0));
                if (std::isfinite(extent))
                    out.authoredUvExtent[axis] = extent;
            }
            out.baseW = dim(out.authoredUvExtent[0]);
            out.baseH = dim(out.authoredUvExtent[1]);
        }
    }
    return out;
}
}
