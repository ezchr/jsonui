#include <algorithm>
#include <cmath>
#include <jsonui/sprite.hpp>

namespace jsonui {
namespace {
float number(const value* v, float fallback) {
    if (v && v->IsBool())
        return float(v->BoolOr());
    if (!v || !v->IsNumber() || !std::isfinite(v->NumberOr()))
        return fallback;
    return static_cast<float>(v->NumberOr());
}

bool boolean(const control& node, const char* name, bool fallback) {
    const auto* v = node.properties.Find(name);
    return v ? v->BoolOr(v->IsInteger() ? v->IntegerOr() != 0 : fallback) : fallback;
}

std::array<float, 2> pair(const value* v, std::array<float, 2> fallback) {
    if (!v || !v->IsArray() || v->ArrayOrEmpty().size() < 2)
        return fallback;
    return {number(&v->ArrayOrEmpty()[0], fallback[0]), number(&v->ArrayOrEmpty()[1], fallback[1])};
}

std::array<float, 2> uv_pair(const value* v) {
    if (!v || !v->IsArray())
        return {};
    return {v->ArrayOrEmpty().empty() ? 0.f : number(&v->ArrayOrEmpty()[0], 0.f),
            v->ArrayOrEmpty().size() < 2 ? 0.f : number(&v->ArrayOrEmpty()[1], 0.f)};
}

void append(std::vector<sprite_quad>& out, rect dst, rect src, rect clip, float texWidth, float texHeight) {
    if (!(dst.width > 0 && dst.height > 0) || !std::isfinite(src.x) || !std::isfinite(src.y) ||
        !std::isfinite(src.width) || !std::isfinite(src.height))
        return;
    const float l = std::max(dst.x, clip.x), t = std::max(dst.y, clip.y);
    const float r = std::min(dst.x + dst.width, clip.x + clip.width),
                b = std::min(dst.y + dst.height, clip.y + clip.height);
    if (r <= l || b <= t)
        return;
    // The batch clamps each vertex UV before interpolation and stencil masking.
    const float u0 = std::clamp(src.x, 0.f, texWidth);
    const float v0 = std::clamp(src.y, 0.f, texHeight);
    const float u1 = std::clamp(src.x + src.width, 0.f, texWidth);
    const float v1 = std::clamp(src.y + src.height, 0.f, texHeight);
    const float sx = (u1 - u0) / dst.width, sy = (v1 - v0) / dst.height;
    out.push_back(
        {{l, t, r - l, b - t}, {u0 + (l - dst.x) * sx, v0 + (t - dst.y) * sy, (r - l) * sx, (b - t) * sy}});
}
}

std::vector<sprite_quad> sprite_geometry(const control& node, const texture_asset& texture) {
    return sprite_geometry(node, texture, 0.f);
}

std::vector<sprite_quad> sprite_geometry(const control& node, const texture_asset& texture, float gui_scale) {
    std::vector<sprite_quad> result;
    if (texture.width <= 0 || texture.height <= 0 || node.alpha <= 0)
        return result;
    auto dst = node.bounds;
    auto uv = uv_pair(node.properties.Find("uv"));
    if (uv[0] == 0.f && uv[1] == 0.f)
        uv = texture.default_uv;
    auto size = uv_pair(node.properties.Find("uv_size"));
    if (size[0] == 0.f && size[1] == 0.f) {
        size = texture.default_uv_size;
        if (size[0] == 0.f || size[1] == 0.f)
            size = {float(texture.width), float(texture.height)};
    }
    rect src{uv[0], uv[1], size[0], size[1]};
    if (!(dst.width > 0 && dst.height > 0))
        return result;
    std::array<float, 4> slice{};
    bool nine = node.nine_slice_override.has_value();
    if (nine)
        slice = *node.nine_slice_override;
    else
        nine = engine::ReadNineSliceMargins(node.properties.Find("nineslice_size"), slice) &&
               std::ranges::any_of(slice, [](float margin) {
                   return margin != 0.f;
               });
    if (!nine && texture.metadata.nine) {
        std::copy_n(texture.metadata.slice, 4, slice.begin());
        nine = true;
    }
    const bool snap = !nine && gui_scale > 0.f && std::isfinite(gui_scale);
    const auto emit = [&](rect bounds, rect source) {
        if (snap) {
            const float logical_per_pixel = 1.f / gui_scale;
            bounds.x = std::trunc(bounds.x * gui_scale) * logical_per_pixel;
            bounds.y = std::trunc(bounds.y * gui_scale) * logical_per_pixel;
            bounds.width = std::ceil(bounds.width * gui_scale) * logical_per_pixel;
            bounds.height = std::ceil(bounds.height * gui_scale) * logical_per_pixel;
        }
        append(result, bounds, source, node.clip, float(texture.width), float(texture.height));
    };
    const auto* tile = node.properties.Find("tiled");
    const std::string_view mode = tile && tile->IsString()      ? std::string_view(tile->StringOrEmpty())
                                  : tile && tile->BoolOr(false) ? "xy"
                                                                : "";
    const bool tileX = mode == "x" || mode == "xy" || mode == "yx";
    const bool tileY = mode == "y" || mode == "xy" || mode == "yx";
    const bool tiled = tileX || tileY;
    const auto* direction = node.properties.Find("clip_direction");
    const std::string_view dir =
        direction && direction->IsString() ? std::string_view(direction->StringOrEmpty()) : "";
    const bool center = dir == "center";
    const bool horizontal = dir == "left" || dir == "right";
    const bool vertical = dir == "up" || dir == "down";
    const auto* boundRatio = node.property_bag.Find("#clip_ratio");
    if (!boundRatio)
        boundRatio = node.property_bag.Find("#clip-ratio");
    float clipRatio = 0.f;
    if (horizontal || vertical || center) {
        clipRatio = number(node.properties.Find("clip_ratio"), 1.f);
        if (boundRatio && (boundRatio->IsNumber() || boundRatio->IsBool()))
            clipRatio = std::clamp(number(boundRatio, clipRatio), 0.f, 1.f);
        clipRatio = node.slider_progress_ratio.value_or(clipRatio);
    }
    if (clipRatio == 1.f)
        return result;

    const bool fill = boolean(node, "fill", false);
    if (!nine && !tiled && clipRatio <= 0.f && (fill || boolean(node, "keep_ratio", true))) {
        const float sx = dst.width / src.width, sy = dst.height / src.height;
        if (fill) {
            if (src.width / src.height <= dst.width / dst.height) {
                const float height = src.width * (dst.height / dst.width);
                src.y += (src.height - height) / 2;
                src.height = height;
            } else {
                const float width = src.height * (dst.width / dst.height);
                src.x += (src.width - width) / 2;
                src.width = width;
            }
        } else {
            float scale = std::min(sx, sy), w = src.width * scale, h = src.height * scale;
            dst.x += (dst.width - w) / 2;
            dst.y += (dst.height - h) / 2;
            dst.width = w;
            dst.height = h;
        }
    }
    const bool pixelperfect = boolean(node, "clip_pixelperfect", true);
    const auto crop = [&](float& origin, float& span, float& uvOrigin, float& uvSpan, float side) {
        if (pixelperfect && uvSpan == 0.f) {
            span = 0.f;
            return;
        }
        const float removed = pixelperfect ? std::floor(clipRatio * uvSpan) / uvSpan : clipRatio;
        const float delta = span * removed;
        const float uvDelta = uvSpan * removed;
        origin += delta * side;
        uvOrigin += uvDelta * side;
        span -= delta;
        uvSpan -= uvDelta;
    };
    const auto* scale = node.properties.Find("tiled_scale");
    const auto tileScale = [&](std::size_t axis) {
        if (!scale || !scale->IsArray())
            return 1.f;
        return axis < scale->ArrayOrEmpty().size() ? number(&scale->ArrayOrEmpty()[axis], 0.f) : 0.f;
    };
    std::size_t tiles = 0;
    const auto draw = [&](rect bounds, rect uvBounds, bool cropped, bool repeated) {
        if (repeated && (bounds.width <= 0 || bounds.height <= 0))
            return;
        auto source = uvBounds;
        if (cropped) {
            if (horizontal || center)
                crop(bounds.x, bounds.width, source.x, source.width, center ? .5f : float(dir == "right"));
            if (vertical || center)
                crop(bounds.y, bounds.height, source.y, source.height, center ? .5f : float(dir == "down"));
        }
        if (!repeated) {
            // The sprite material culls back faces. Reversing both destination axes
            // preserves winding, so move the origin and reverse both UV axes.
            if (nine && bounds.width < 0 && bounds.height < 0) {
                bounds = {bounds.x + bounds.width, bounds.y + bounds.height, -bounds.width, -bounds.height};
                source = {source.x + source.width, source.y + source.height, -source.width, -source.height};
            }
            emit(bounds, source);
            return;
        }
        if (!(bounds.width > 0 && bounds.height > 0))
            return;
        // The clipped tiler receives the original UV rectangle and the cropped destination.
        const float width = tileX ? uvBounds.width * tileScale(0) : bounds.width;
        const float height = tileY ? uvBounds.height * tileScale(1) : bounds.height;
        if (!(width > 0 && height > 0))
            return;
        for (float x = 0; x < bounds.width && tiles < 16384; x += width) {
            for (float y = 0; y < bounds.height && tiles < 16384; y += height, ++tiles) {
                const float w = std::min(width, bounds.width - x);
                const float h = std::min(height, bounds.height - y);
                emit({bounds.x + x, bounds.y + y, w, h},
                     {uvBounds.x, uvBounds.y, uvBounds.width * w / width, uvBounds.height * h / height});
            }
        }
    };
    if (nine) {
        const auto base = pair(node.properties.Find("base_size"),
                               {float(texture.metadata.baseW), float(texture.metadata.baseH)});
        const bool hasBase = base[0] > 0.f && base[1] > 0.f;
        const float scaleX = hasBase ? src.width / base[0] : float(src.width != 0.f);
        const float scaleY = hasBase ? src.height / base[1] : float(src.height != 0.f);
        const float dl = slice[0], dt = slice[1], dr = slice[2], db = slice[3];
        const float l = dl * scaleX, t = dt * scaleY, r = dr * scaleX, b = db * scaleY;
        float xs[]{src.x, src.x + l, src.x + src.width - r, src.x + src.width},
            ys[]{src.y, src.y + t, src.y + src.height - b, src.y + src.height};
        float xd[]{dst.x, dst.x + dl, dst.x + dst.width - dr, dst.x + dst.width},
            yd[]{dst.y, dst.y + dt, dst.y + dst.height - db, dst.y + dst.height};
        constexpr std::array order{
            std::array{0, 0}, std::array{1, 0}, std::array{0, 1}, std::array{1, 1}, std::array{2, 0},
            std::array{0, 2}, std::array{2, 1}, std::array{1, 2}, std::array{2, 2},
        };
        for (const auto& [x, y] : order) {
            const bool middle = x == 1 && y == 1;
            bool cropped = clipRatio != 0.f;
            bool repeated = (tiled && middle) || (x == 1 && tileY) || (y == 1 && tileX);
            if (clipRatio < 0.f && !middle)
                continue;
            if (clipRatio > 0.f) {
                if (center) {
                    if (x != 1 && y != 1)
                        continue;
                } else {
                    const int cell = horizontal ? x : y;
                    const int anchor = dir == "right" || dir == "down" ? 2 : 0;
                    const bool tilingAxis = horizontal ? tileX : tileY;
                    if (cell != 1 && (cell != anchor || (tilingAxis && x != 1 && y != 1)))
                        continue;
                    cropped = cell == 1;
                    repeated = middle ? tiled : tilingAxis;
                }
            }
            draw({xd[x], yd[y], xd[x + 1] - xd[x], yd[y + 1] - yd[y]},
                 {xs[x], ys[y], xs[x + 1] - xs[x], ys[y + 1] - ys[y]}, cropped, repeated);
        }
    } else
        draw(dst, src, clipRatio > 0.f, tiled);
    return result;
}
}
