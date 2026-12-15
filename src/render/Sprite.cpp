#include <algorithm>
#include <cmath>
#include <jsonui/sprite.hpp>

namespace jsonui {
namespace {
float number(const value* v, float fallback) {
    if (!v || !v->IsNumber() || !std::isfinite(v->NumberOr()))
        return fallback;
    return static_cast<float>(v->NumberOr());
}

bool boolean(const control& node, const char* name, bool fallback) {
    const auto* v = node.properties.Find(name);
    return v ? v->BoolOr(fallback) : fallback;
}

std::array<float, 2> pair(const value* v, std::array<float, 2> fallback) {
    if (!v || !v->IsArray() || v->ArrayOrEmpty().size() < 2)
        return fallback;
    return {number(&v->ArrayOrEmpty()[0], fallback[0]), number(&v->ArrayOrEmpty()[1], fallback[1])};
}

void append(std::vector<sprite_quad>& out, rect dst, rect src, rect clip) {
    if (dst.width <= 0 || dst.height <= 0 || src.width <= 0 || src.height <= 0)
        return;
    const float l = std::max(dst.x, clip.x), t = std::max(dst.y, clip.y);
    const float r = std::min(dst.x + dst.width, clip.x + clip.width),
                b = std::min(dst.y + dst.height, clip.y + clip.height);
    if (r <= l || b <= t)
        return;
    const float sx = src.width / dst.width, sy = src.height / dst.height;
    out.push_back({{l, t, r - l, b - t},
                   {src.x + (l - dst.x) * sx, src.y + (t - dst.y) * sy, (r - l) * sx, (b - t) * sy}});
}

void fit(float& first, float& last, float limit) {
    first = std::max(0.f, first);
    last = std::max(0.f, last);
    if (first + last > limit && first + last > 0) {
        const float ratio = limit / (first + last);
        first *= ratio;
        last *= ratio;
    }
}
}

std::vector<sprite_quad> sprite_geometry(const control& node, const texture_asset& texture) {
    std::vector<sprite_quad> result;
    if (texture.width <= 0 || texture.height <= 0 || node.alpha <= 0)
        return result;
    auto dst = node.bounds;
    const auto uv = pair(node.properties.Find("uv"), {0, 0});
    auto size =
        pair(node.properties.Find("uv_size"), {float(texture.width) - uv[0], float(texture.height) - uv[1]});
    if (size[0] <= 0)
        size[0] = texture.width - uv[0];
    if (size[1] <= 0)
        size[1] = texture.height - uv[1];
    rect src{std::clamp(uv[0], 0.f, float(texture.width)), std::clamp(uv[1], 0.f, float(texture.height)),
             size[0], size[1]};
    src.width = std::min(src.width, texture.width - src.x);
    src.height = std::min(src.height, texture.height - src.y);
    if (!(dst.width > 0 && dst.height > 0 && src.width > 0 && src.height > 0))
        return result;
    float slice[4]{};
    bool nine = engine::ReadNineSlice(node.properties.Find("nineslice_size"), slice);
    if (!node.properties.Find("nineslice_size") && texture.metadata.nine) {
        std::copy_n(texture.metadata.slice, 4, slice);
        nine = true;
    }
    const auto* tile = node.properties.Find("tiled");
    const auto tile_mode = tile && tile->IsString()      ? tile->StringOrEmpty()
                           : tile && tile->BoolOr(false) ? "xy"
                                                         : "";
    if (!nine && tile_mode.empty() && boolean(node, "keep_ratio", true)) {
        const float sx = dst.width / src.width, sy = dst.height / src.height;
        if (boolean(node, "fill", false)) {
            float scale = std::max(sx, sy), w = dst.width / scale, h = dst.height / scale;
            src.x += (src.width - w) / 2;
            src.y += (src.height - h) / 2;
            src.width = w;
            src.height = h;
        } else {
            float scale = std::min(sx, sy), w = src.width * scale, h = src.height * scale;
            dst.x += (dst.width - w) / 2;
            dst.y += (dst.height - h) / 2;
            dst.width = w;
            dst.height = h;
        }
    }
    const value* clip_ratio = node.property_bag.Find("#clip-ratio");
    if (!clip_ratio)
        clip_ratio = node.property_bag.Find("#clip_ratio");
    if (!clip_ratio)
        clip_ratio = node.properties.Find("clip_ratio");
    const auto* direction = node.properties.Find("clip_direction");
    const auto dir = direction ? direction->StringOr("none") : "none";
    const float ratio = std::clamp(number(clip_ratio, 0), 0.f, 1.f);
    const auto crop = [&](bool horizontal, bool high, bool center) {
        float& span = horizontal ? dst.width : dst.height;
        const float texels = horizontal ? src.width : src.height;
        float removed = ratio;
        if (boolean(node, "clip_pixelperfect", true) && texels > 0)
            removed = std::floor(ratio * texels) / texels;
        const float offset = span * removed * (center ? 0.5f : high ? 1.f : 0.f);
        return std::pair{offset, span * (1 - removed)};
    };
    rect clip = node.clip;
    if (ratio > 0 && dir != "none") {
        rect visible = dst;
        if (dir == "left" || dir == "right" || dir == "center" || dir == "center_horizontal") {
            auto [off, span] = crop(true, dir == "right", dir.starts_with("center"));
            visible.x += off;
            visible.width = span;
        }
        if (dir == "up" || dir == "down" || dir == "center" || dir == "center_vertical") {
            auto [off, span] = crop(false, dir == "down", dir.starts_with("center"));
            visible.y += off;
            visible.height = span;
        }
        const float x = std::max(clip.x, visible.x), y = std::max(clip.y, visible.y);
        clip = {x, y, std::max(0.f, std::min(clip.x + clip.width, visible.x + visible.width) - x),
                std::max(0.f, std::min(clip.y + clip.height, visible.y + visible.height) - y)};
    }
    if (nine) {
        auto base = pair(node.properties.Find("base_size"),
                         {float(texture.metadata.baseW), float(texture.metadata.baseH)});
        if (base[0] <= 0)
            base[0] = src.width;
        if (base[1] <= 0)
            base[1] = src.height;

        float l = slice[0] * src.width / base[0], t = slice[1] * src.height / base[1],
              r = slice[2] * src.width / base[0], b = slice[3] * src.height / base[1];
        fit(l, r, src.width);
        fit(t, b, src.height);
        float dl = slice[0], dt = slice[1], dr = slice[2], db = slice[3];
        fit(dl, dr, dst.width);
        fit(dt, db, dst.height);
        float xs[]{src.x, src.x + l, src.x + src.width - r, src.x + src.width},
            ys[]{src.y, src.y + t, src.y + src.height - b, src.y + src.height};
        float xd[]{dst.x, dst.x + dl, dst.x + dst.width - dr, dst.x + dst.width},
            yd[]{dst.y, dst.y + dt, dst.y + dst.height - db, dst.y + dst.height};
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 3; ++x)
                append(result, {xd[x], yd[y], xd[x + 1] - xd[x], yd[y + 1] - yd[y]},
                       {xs[x], ys[y], xs[x + 1] - xs[x], ys[y + 1] - ys[y]}, clip);
    } else if (!tile_mode.empty()) {
        const auto* authored = node.properties.Find("tiled_scale");
        float uniform = number(authored, 1.f);
        auto scale = pair(authored, {uniform, uniform});
        const bool tx = tile_mode != "y", ty = tile_mode != "x";
        const float w = tx ? std::max(.5f, src.width * scale[0]) : dst.width,
                    h = ty ? std::max(.5f, src.height * scale[1]) : dst.height;
        size_t work = 0;
        for (float y = 0; y < dst.height && work < 16384; y += h) {
            for (float x = 0; x < dst.width && work < 16384; x += w, ++work) {
                const float dw = std::min(w, dst.width - x), dh = std::min(h, dst.height - y);
                append(result, {dst.x + x, dst.y + y, dw, dh},
                       {src.x, src.y, src.width * dw / w, src.height * dh / h}, clip);
            }
            if (y + h == y)
                break;
        }
    } else
        append(result, dst, src, clip);
    return result;
}
}
