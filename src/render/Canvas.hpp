#pragma once
// Software raster primitives shared by the frame renderer and the custom renderers.
#include <jsonui/frame.hpp>
#include <jsonui/image.hpp>
#include <jsonui/value.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace jsonui::raster {

struct irect {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;

    bool empty() const {
        return x1 <= x0 || y1 <= y0;
    }
};

inline irect intersect(irect a, irect b) {
    return {std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
}

struct rgba {
    float r = 1, g = 1, b = 1, a = 1;
};

inline rgba unpack(std::uint32_t c) {
    return {(c & 255) / 255.f, ((c >> 8) & 255) / 255.f, ((c >> 16) & 255) / 255.f,
            ((c >> 24) & 255) / 255.f};
}

inline rgba color_of(const value* v) {
    rgba c;
    if (v && v->IsArray()) {
        const auto& a = v->ArrayOrEmpty();
        float* out[4] = {&c.r, &c.g, &c.b, &c.a};
        for (std::size_t i = 0; i < 4 && i < a.size(); ++i)
            if (a[i].IsNumber() && std::isfinite(a[i].NumberOr()))
                *out[i] = std::clamp(static_cast<float>(a[i].NumberOr()), 0.f, 1.f);
    } else if (v && v->IsNumber())
        c.r = c.g = c.b = std::clamp(static_cast<float>(v->NumberOr()), 0.f, 1.f);
    return c;
}

inline bool flag(const value& props, const char* key, bool fallback = false) {
    const auto* v = props.Find(key);
    if (!v)
        return fallback;
    if (v->IsBool())
        return v->BoolOr();
    if (v->IsNumber())
        return v->NumberOr() != 0;
    return fallback;
}

// Source-over with straight alpha in the destination.
// A channel in [0, 1] as a byte, rounding halves up exactly like std::lround (which is a libm call,
// and this runs four times per blended pixel).
inline std::uint8_t to_byte(float v) noexcept {
    const float scaled = std::clamp(v, 0.f, 1.f) * 255.f;
    const auto whole = static_cast<int>(scaled);
    return static_cast<std::uint8_t>(whole + (scaled - static_cast<float>(whole) >= 0.5f));
}

inline void blend(std::uint8_t* d, float r, float g, float b, float a) {
    if (a <= 0)
        return;
    if (a >= 1) {
        d[0] = to_byte(r);
        d[1] = to_byte(g);
        d[2] = to_byte(b);
        d[3] = 255;
        return;
    }
    const float da = d[3] / 255.f;
    const float oa = a + da * (1 - a);
    if (oa <= 0)
        return;
    const auto mix = [&](std::uint8_t dst, float src) {
        const float v = (src * a + (dst / 255.f) * da * (1 - a)) / oa;
        return to_byte(v);
    };
    d[0] = mix(d[0], r);
    d[1] = mix(d[1], g);
    d[2] = mix(d[2], b);
    d[3] = to_byte(oa);
}

// A stretched texel often covers an entire row of an overlay. Only reuse a
// result for identical destination bytes, so fractional alpha rounds exactly
// as it does in blend(), even on a partially painted target.
inline void blend_span(std::uint8_t* dst, int count, rgba c) {
    if (count <= 0 || c.a <= 0)
        return;
    if (c.a >= 1) {
        const std::uint8_t pixel[] = {to_byte(c.r), to_byte(c.g), to_byte(c.b), 255};
        for (int i = 0; i < count; ++i, dst += 4)
            std::memcpy(dst, pixel, 4);
        return;
    }
    std::uint32_t previous, result;
    std::memcpy(&previous, dst, 4);
    blend(dst, c.r, c.g, c.b, c.a);
    std::memcpy(&result, dst, 4);
    for (int i = 1; i < count; ++i) {
        dst += 4;
        std::uint32_t input;
        std::memcpy(&input, dst, 4);
        if (input == previous) {
            std::memcpy(dst, &result, 4);
        } else {
            previous = input;
            blend(dst, c.r, c.g, c.b, c.a);
            std::memcpy(&result, dst, 4);
        }
    }
}

enum class sample_mode { color, sdf, coverage };

struct canvas {
    image& img;
    float gs;
    irect bounds;

    // GUI rect -> physical pixels: origins truncate toward zero, extents round upward.
    irect snap(rect r) const {
        const float x = r.x * gs, y = r.y * gs;
        const int x0 = static_cast<int>(std::trunc(x)), y0 = static_cast<int>(std::trunc(y));
        const int w = static_cast<int>(std::ceil(r.width * gs - 1e-3f)),
                  h = static_cast<int>(std::ceil(r.height * gs - 1e-3f));
        return {x0, y0, x0 + std::max(0, w), y0 + std::max(0, h)};
    }

    irect clip_of(rect r) const {
        return intersect(bounds,
                         {static_cast<int>(std::lround(r.x * gs)), static_cast<int>(std::lround(r.y * gs)),
                          static_cast<int>(std::lround((r.x + r.width) * gs)),
                          static_cast<int>(std::lround((r.y + r.height) * gs))});
    }

    void fill(rect dst, irect clip, rgba c) {
        const auto area = intersect(snap(dst), clip);
        if (area.empty() || c.a <= 0)
            return;
        for (int y = area.y0; y < area.y1; ++y)
            blend_span(img.rgba.data() + (std::size_t(y) * img.width + area.x0) * 4, area.x1 - area.x0, c);
    }

    void textured(rect dst, rect src, const image& tex, irect clip, rgba tint, bool bilinear, bool grayscale,
                  sample_mode mode = sample_mode::color, float shear = 0) {
        if (tex.empty() || dst.width <= 0 || dst.height <= 0 ||
            tint.a <= 0)
            return;
        auto box = snap(dst);
        const int shear_px = shear != 0 ? static_cast<int>(std::ceil(std::fabs(shear) * gs)) : 0;
        irect reach = box;
        reach.x1 += shear_px;
        const auto area = intersect(reach, clip);
        if (area.empty())
            return;
        const float pw = static_cast<float>(box.x1 - box.x0), ph = static_cast<float>(box.y1 - box.y0);
        if (pw <= 0 || ph <= 0)
            return;
        const float sx0 = std::min(src.x, src.x + src.width), sx1 = std::max(src.x, src.x + src.width);
        const float sy0 = std::min(src.y, src.y + src.height), sy1 = std::max(src.y, src.y + src.height);
        const int tx0 = std::clamp(static_cast<int>(std::floor(sx0)), 0, tex.width - 1);
        const int tx1 = std::clamp(static_cast<int>(std::ceil(sx1)) - 1, tx0, tex.width - 1);
        const int ty0 = std::clamp(static_cast<int>(std::floor(sy0)), 0, tex.height - 1);
        const int ty1 = std::clamp(static_cast<int>(std::ceil(sy1)) - 1, ty0, tex.height - 1);
        const float texel_px = src.width == 0 ? pw : pw / std::fabs(src.width);
        // Precompute point-sample runs once per quad, including mirrored UVs
        // and clipped origins. Use the scalar sampling formula at boundaries.
        if (!bilinear && !grayscale && mode == sample_mode::color && !shear_px &&
            area.x1 - area.x0 >= 32 && area.y1 - area.y0 >= 4 && texel_px >= 4 &&
            &tex != &img) {
            struct Run { int x, count, sx; };
            std::vector<Run> runs;
            runs.reserve(std::min(tx1 - tx0 + 1, area.x1 - area.x0));
            for (int x = area.x0; x < area.x1; ++x) {
                const float fx = (static_cast<float>(x - box.x0) + .5f) / pw;
                if (fx < 0 || fx >= 1)
                    continue;
                const int sx = std::clamp(static_cast<int>(std::floor(src.x + fx * src.width)), tx0, tx1);
                if (!runs.empty() && runs.back().sx == sx)
                    ++runs.back().count;
                else
                    runs.push_back({x, 1, sx});
            }
            for (int y = area.y0; y < area.y1; ++y) {
                const float fy = (static_cast<float>(y - box.y0) + .5f) / ph;
                if (fy < 0 || fy > 1)
                    continue;
                const int sy = std::clamp(static_cast<int>(std::floor(src.y + fy * src.height)), ty0, ty1);
                auto* row = img.rgba.data() + std::size_t(y) * img.width * 4;
                for (const auto& run : runs) {
                    const auto* p = tex.pixel(run.sx, sy);
                    blend_span(row + std::size_t(run.x) * 4, run.count,
                               {p[0] / 255.f * tint.r, p[1] / 255.f * tint.g,
                                p[2] / 255.f * tint.b, p[3] / 255.f * tint.a});
                }
            }
            return;
        }
        // Common sprite path: unmodified point-sampled texture, no tint/filter/shear.
        // Preserve the exact source-over implementation for partially transparent pixels.
        if (!bilinear && !grayscale && mode == sample_mode::color && shear_px == 0 && tint.r == 1.f &&
            tint.g == 1.f && tint.b == 1.f && tint.a == 1.f) {
            for (int y = area.y0; y < area.y1; ++y) {
                const float fy = (static_cast<float>(y - box.y0) + .5f) / ph;
                if (fy < 0 || fy > 1)
                    continue;
                const int sy = std::clamp(static_cast<int>(std::floor(src.y + fy * src.height)), ty0, ty1);
                auto* dstPixel = img.rgba.data() + (std::size_t(y) * img.width + area.x0) * 4;
                for (int x = area.x0; x < area.x1; ++x, dstPixel += 4) {
                    const float fx = (static_cast<float>(x - box.x0) + .5f) / pw;
                    if (fx < 0 || fx >= 1)
                        continue;
                    const int sx = std::clamp(static_cast<int>(std::floor(src.x + fx * src.width)), tx0, tx1);
                    const auto* srcPixel = tex.pixel(sx, sy);
                    if (srcPixel[3] == 255)
                        std::memcpy(dstPixel, srcPixel, 4);
                    else if (srcPixel[3] != 0)
                        blend(dstPixel, srcPixel[0] / 255.f, srcPixel[1] / 255.f, srcPixel[2] / 255.f,
                              srcPixel[3] / 255.f);
                }
            }
            return;
        }
        const auto fetch = [&](int x, int y, float out[4]) {
            x = std::clamp(x, tx0, tx1);
            y = std::clamp(y, ty0, ty1);
            const auto* p = tex.pixel(x, y);
            for (int i = 0; i < 4; ++i)
                out[i] = p[i] / 255.f;
        };
        for (int y = area.y0; y < area.y1; ++y) {
            const float fy = (static_cast<float>(y - box.y0) + .5f) / ph;
            if (fy < 0 || fy > 1)
                continue;
            const int offset = shear_px ? static_cast<int>(std::lround((1 - fy) * shear * gs)) : 0;
            const float v = src.y + fy * src.height;
            for (int x = area.x0; x < area.x1; ++x) {
                const float fx = (static_cast<float>(x - offset - box.x0) + .5f) / pw;
                if (fx < 0 || fx >= 1)
                    continue;
                const float u = src.x + fx * src.width;
                float t[4];
                if (bilinear || mode == sample_mode::sdf) {
                    const float uu = u - .5f, vv = v - .5f;
                    const int ix = static_cast<int>(std::floor(uu)), iy = static_cast<int>(std::floor(vv));
                    const float ax = uu - static_cast<float>(ix), ay = vv - static_cast<float>(iy);
                    float a00[4], a10[4], a01[4], a11[4];
                    fetch(ix, iy, a00);
                    fetch(ix + 1, iy, a10);
                    fetch(ix, iy + 1, a01);
                    fetch(ix + 1, iy + 1, a11);
                    for (int i = 0; i < 4; ++i) {
                        // Interpolate premultiplied colour so transparent texels do not bleed.
                        if (i < 3 && mode == sample_mode::color) {
                            const float top = a00[i] * a00[3] * (1 - ax) + a10[i] * a10[3] * ax;
                            const float bottom = a01[i] * a01[3] * (1 - ax) + a11[i] * a11[3] * ax;
                            t[i] = top * (1 - ay) + bottom * ay;
                        } else {
                            const float top = a00[i] * (1 - ax) + a10[i] * ax;
                            const float bottom = a01[i] * (1 - ax) + a11[i] * ax;
                            t[i] = top * (1 - ay) + bottom * ay;
                        }
                    }
                    if (mode == sample_mode::color && t[3] > 0)
                        for (int i = 0; i < 3; ++i)
                            t[i] /= t[3];
                } else
                    fetch(static_cast<int>(std::floor(u)), static_cast<int>(std::floor(v)), t);
                float r = t[0], g = t[1], b = t[2], a = t[3];
                if (mode == sample_mode::sdf) {
                    const float median = std::max(std::min(t[0], t[1]), std::min(std::max(t[0], t[1]), t[2]));
                    const float range = std::max(1.f, texel_px * 4.f);
                    a = std::clamp((median - .5f) * range + .5f, 0.f, 1.f);
                    r = g = b = 1;
                } else if (mode == sample_mode::coverage) {
                    r = g = b = 1;
                }
                if (grayscale) {
                    const float l = r * .299f + g * .587f + b * .114f;
                    r = g = b = l;
                }
                blend(img.rgba.data() + (std::size_t(y) * std::size_t(img.width) + std::size_t(x)) * 4,
                      r * tint.r, g * tint.g, b * tint.b, a * tint.a);
            }
        }
    }

    // Draws a texture region through an affine map: dst = origin + u*axis_x + v*axis_y for u,v in [0,1].
    void affine(rect src, const image& tex, irect clip, rgba tint, float ox, float oy, float ux, float uy,
                float vx, float vy, sample_mode mode = sample_mode::color) {
        if (tex.empty() || tint.a <= 0)
            return;
        const float det = ux * vy - uy * vx;
        if (std::abs(det) < 1e-6f)
            return;
        const float xs[] = {ox, ox + ux, ox + vx, ox + ux + vx}, ys[] = {oy, oy + uy, oy + vy, oy + uy + vy};
        irect box{static_cast<int>(std::floor(*std::min_element(xs, xs + 4) * gs)),
                  static_cast<int>(std::floor(*std::min_element(ys, ys + 4) * gs)),
                  static_cast<int>(std::ceil(*std::max_element(xs, xs + 4) * gs)),
                  static_cast<int>(std::ceil(*std::max_element(ys, ys + 4) * gs))};
        box = intersect(box, clip);
        for (int y = box.y0; y < box.y1; ++y)
            for (int x = box.x0; x < box.x1; ++x) {
                const float px = (static_cast<float>(x) + .5f) / gs - ox,
                            py = (static_cast<float>(y) + .5f) / gs - oy;
                const float u = (px * vy - py * vx) / det, v = (py * ux - px * uy) / det;
                if (u < 0 || u >= 1 || v < 0 || v >= 1)
                    continue;
                const int tx = std::clamp(static_cast<int>(src.x + u * src.width), 0, tex.width - 1);
                const int ty = std::clamp(static_cast<int>(src.y + v * src.height), 0, tex.height - 1);
                const auto* t = tex.pixel(tx, ty);
                float r = t[0] / 255.f, g = t[1] / 255.f, b = t[2] / 255.f, a = t[3] / 255.f;
                if (mode != sample_mode::color)
                    r = g = b = 1;
                blend(img.rgba.data() + (std::size_t(y) * std::size_t(img.width) + std::size_t(x)) * 4,
                      r * tint.r, g * tint.g, b * tint.b, a * tint.a);
            }
    }

    // One-minus-destination blending (the crosshair material): white texels invert what is behind.
    void invert(rect dst, rect src, const image& tex, irect clip) {
        const auto box = snap(dst);
        const auto area = intersect(box, clip);
        const float pw = static_cast<float>(box.x1 - box.x0), ph = static_cast<float>(box.y1 - box.y0);
        if (area.empty() || pw <= 0 || ph <= 0 || tex.empty())
            return;
        for (int y = area.y0; y < area.y1; ++y)
            for (int x = area.x0; x < area.x1; ++x) {
                const int tx = std::clamp(static_cast<int>(src.x + (x - box.x0 + .5f) / pw * src.width), 0,
                                          tex.width - 1);
                const int ty = std::clamp(static_cast<int>(src.y + (y - box.y0 + .5f) / ph * src.height), 0,
                                          tex.height - 1);
                const auto* t = tex.pixel(tx, ty);
                if (!t[3])
                    continue;
                auto* d = img.rgba.data() + (std::size_t(y) * std::size_t(img.width) + std::size_t(x)) * 4;
                const float a = t[3] / 255.f;
                for (int i = 0; i < 3; ++i) {
                    const float s = t[i] / 255.f, dv = d[i] / 255.f;
                    const float out = s * (1 - dv) + dv * (1 - s);
                    d[i] = to_byte(dv + (out - dv) * a);
                }
                d[3] = std::max<std::uint8_t>(d[3], t[3]);
            }
    }
};

}
