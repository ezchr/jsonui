#include <jsonui/detail/LabelStyle.hpp>
#include <jsonui/render.hpp>
#include <jsonui/sprite.hpp>

#include "Canvas.hpp"
#include "CustomRenderers.hpp"

#include <unordered_map>
#include <utility>

#include <algorithm>
#include <array>
#include <cmath>

namespace jsonui {
namespace {
using namespace raster;

std::int64_t bag_integer(const control& c, const char* key, std::int64_t fallback) {
    if (const auto* v = c.property_bag.Find(key); v && v->IsNumber())
        return v->IntegerOr(fallback);
    return fallback;
}

}

renderer::renderer(std::shared_ptr<const assets> resources, std::shared_ptr<const font_system> fonts)
    : resources_(std::move(resources)), fonts_(std::move(fonts)) {
    if (!fonts_)
        fonts_ = std::make_shared<font_system>();
}

std::vector<sound_event> renderer::take_sounds() {
    return std::exchange(sounds_, {});
}

void renderer::set_custom_renderer(custom_renderer hook) {
    custom_ = std::move(hook);
}

image renderer::render(const frame& scene, const render_options& options) {
    image out;
    const float gs = options.gui_scale > 0 && std::isfinite(options.gui_scale) ? options.gui_scale : 1.f;
    out.width = std::clamp(static_cast<int>(std::lround(scene.viewport.width * gs)), 1, 16384);
    out.height = std::clamp(static_cast<int>(std::lround(scene.viewport.height * gs)), 1, 16384);
    out.rgba.assign(std::size_t(out.width) * std::size_t(out.height) * 4, 0);
    render_into(out, scene, options);
    return out;
}

void renderer::render_into(image& target, const frame& scene, const render_options& options) {
    stats_ = {};
    if (options.presented_sprites)
        options.presented_sprites->clear();
    if (target.empty())
        return;
    const float gs = options.gui_scale > 0 && std::isfinite(options.gui_scale) ? options.gui_scale : 1.f;
    if (options.clear) {
        for (std::size_t i = 0; i < target.rgba.size(); i += 4) {
            target.rgba[i] = options.clear & 255;
            target.rgba[i + 1] = (options.clear >> 8) & 255;
            target.rgba[i + 2] = (options.clear >> 16) & 255;
            target.rgba[i + 3] = (options.clear >> 24) & 255;
        }
    }
    canvas cv{target, gs, {0, 0, target.width, target.height}};
    for (const auto& draw : scene.draws) {
        if (draw.control_index >= scene.controls.size())
            continue;
        const auto& c = scene.controls[draw.control_index];
        if (c.alpha <= 0 || c.bounds.width <= 0 || c.bounds.height <= 0)
            continue;
        const auto clip = cv.clip_of(c.clip);
        if (clip.empty())
            continue;
        const auto& p = c.properties;
        if (draw.kind == command_kind::image) {
            const auto* ref = p.Find("texture");
            if (!ref || !ref->IsString() || ref->StringOrEmpty().empty() || !resources_)
                continue;
            const auto provider = texture_file_system(p);
            const auto tex = resources_->texture(ref->StringOrEmpty(), provider);
            const auto pixels = tex ? resources_->pixels(ref->StringOrEmpty(), provider) : nullptr;
            if (!tex || !pixels) {
                ++stats_.missing_textures;
                continue;
            }
            auto info = *tex;
            info.width = pixels->width;
            info.height = pixels->height;
            auto tint = color_of(p.Find("color"));
            tint.a *= c.alpha;
            const bool bilinear = flag(p, "bilinear");
            const bool gray = flag(p, "grayscale");
            const auto quads = sprite_geometry(c, info, gs);
            for (const auto& quad : quads)
                cv.textured(quad.destination, quad.source, *pixels, clip, tint, bilinear, gray);
            if (!quads.empty() && options.presented_sprites)
                options.presented_sprites->push_back({draw.control_index});
            ++stats_.images;
        } else if (draw.kind == command_kind::label) {
            if (!fonts_)
                continue;
            const bool editing = c.property_bag.Find("#edit_display_text") != nullptr;
            const auto* display = c.property_bag.Find("#edit_display_text");
            const std::string& text = editing && display->IsString() ? display->StringOrEmpty() : c.text;
            auto style = detail::label_style(p);
            style.color = detail::label_color(p.Find("color"), c.alpha);
            style.wrap_width = c.bounds.width;
            style.gui_scale = gs;
            style.time = options.time;
            style.editing = editing;
            if (!editing)
                style.max_height = c.bounds.height;
            const auto layout = fonts_->layout(text, style);
            const float ox = c.bounds.x, oy = c.bounds.y;
            // Selection highlight before glyphs.
            const bool selected =
                c.property_bag.Find("#edit_selected") && c.property_bag.Find("#edit_selected")->BoolOr(false);
            if (editing && selected && !layout.edit_lines.empty()) {
                const auto caret =
                    static_cast<std::size_t>(std::max<std::int64_t>(0, bag_integer(c, "#edit_caret", 0)));
                const auto anchor = static_cast<std::size_t>(std::max<std::int64_t>(
                    0, bag_integer(c, "#edit_anchor", static_cast<std::int64_t>(caret))));
                const auto lo = std::min(caret, anchor), hi = std::max(caret, anchor);
                if (lo != hi)
                    for (const auto& line : layout.edit_lines) {
                        float x0 = 0, x1 = 0;
                        bool any = false;
                        for (std::size_t i = 0; i + 1 < line.stops.size(); ++i) {
                            const auto a = line.stops[i], b = line.stops[i + 1];
                            if (b.byte <= lo || a.byte >= hi)
                                continue;
                            x0 = any ? std::min(x0, a.x) : a.x;
                            x1 = std::max(x1, b.x);
                            any = true;
                        }
                        if (any)
                            cv.fill({ox + x0, oy + line.y, x1 - x0, line.height}, clip,
                                    {.2f, .4f, 1.f, .5f * c.alpha});
                    }
            }
            for (const auto& q : layout.quads) {
                const rect dst{ox + q.dst.x, oy + q.dst.y, q.dst.width, q.dst.height};
                const auto tint = unpack(q.color);
                if (q.kind == glyph_kind::solid) {
                    cv.fill(dst, clip, tint);
                    continue;
                }
                const auto* page = fonts_->page(q.page);
                if (!page)
                    continue;
                // A bitmap glyph drawn with fewer pixels than its cell has texels is filtered:
                // nearest sampling drops whole columns of the one-texel strokes ('t' drawn as ':').
                const bool minified = dst.height * gs < q.src.height - .01f || dst.width * gs < q.src.width - .01f;
                const bool linear = q.kind != glyph_kind::bitmap || minified ||
                                    (q.smooth && static_cast<int>(gs + .5f) % 2 == 1);
                cv.textured(dst, q.src, *page, clip, tint, linear, false,
                            q.kind == glyph_kind::sdf        ? sample_mode::sdf
                            : q.kind == glyph_kind::coverage ? sample_mode::coverage
                                                             : sample_mode::color,
                            q.italic ? q.dst.height / 8.f : 0.f);
                ++stats_.glyphs;
            }
            if (editing && selected && std::fmod(std::max(0.0, options.time), 1.0) < .5) {
                const auto caret =
                    static_cast<std::size_t>(std::max<std::int64_t>(0, bag_integer(c, "#edit_caret", 0)));
                const edit_line* best = nullptr;
                float x = 0;
                for (const auto& line : layout.edit_lines)
                    for (const auto& stop : line.stops)
                        if (stop.byte == caret) {
                            best = &line;
                            x = stop.x;
                        }
                if (!best && !layout.edit_lines.empty()) {
                    best = &layout.edit_lines.back();
                    x = best->stops.empty() ? 0 : best->stops.back().x;
                }
                if (best) {
                    auto tint = unpack(style.color);
                    cv.fill({ox + x, oy + best->y - style.size * .5f, std::max(1.f / gs, style.size * .5f),
                             best->height},
                            clip, tint);
                }
            }
            ++stats_.labels;
        } else if (draw.kind == command_kind::custom) {
            ++stats_.customs;
            if (custom_ && custom_(c, target, gs))
                continue;
            const auto* name = p.Find("renderer");
            const std::string renderer_name =
                name && name->IsString() ? name->StringOrEmpty() : std::string();
            using states = std::unordered_map<std::string, raster::custom_state>;
            if (!custom_state_)
                custom_state_ = std::make_shared<states>();
            auto& state = (*std::static_pointer_cast<states>(custom_state_))[c.path];
            bool drawn = false;
            if (renderer_name == "gradient_renderer") {
                auto c1 = color_of(p.Find("color1"));
                auto c2 = color_of(p.Find("color2"));
                const auto* dir = p.Find("gradient_direction");
                const bool horizontal = dir && dir->IsString() && dir->StringOrEmpty() == "horizontal";
                const auto full = cv.snap(c.bounds);
                const auto box = intersect(full, clip);
                if (!horizontal && !box.empty()) {
                    for (int y = box.y0; y < box.y1; ++y) {
                        const float t = (y - full.y0 + .5f) / std::max(1, full.y1 - full.y0);
                        blend_span(target.rgba.data() + (std::size_t(y) * target.width + box.x0) * 4,
                                   box.x1 - box.x0,
                                   {c1.r + (c2.r - c1.r) * t, c1.g + (c2.g - c1.g) * t,
                                    c1.b + (c2.b - c1.b) * t, (c1.a + (c2.a - c1.a) * t) * c.alpha});
                    }
                } else
                    for (int y = box.y0; y < box.y1; ++y)
                        for (int x = box.x0; x < box.x1; ++x) {
                            const float t = horizontal ? (x - full.x0 + .5f) / std::max(1, full.x1 - full.x0)
                                                       : (y - full.y0 + .5f) / std::max(1, full.y1 - full.y0);
                            blend(target.rgba.data() +
                                      (std::size_t(y) * std::size_t(target.width) + std::size_t(x)) * 4,
                                  c1.r + (c2.r - c1.r) * t, c1.g + (c2.g - c1.g) * t,
                                  c1.b + (c2.b - c1.b) * t, (c1.a + (c2.a - c1.a) * t) * c.alpha);
                        }
                drawn = true;
            } else {
                raster::custom_context context{cv,
                                               clip,
                                               c,
                                               scene,
                                               options.hud,
                                               resources_.get(),
                                               fonts_.get(),
                                               &options.host_images,
                                               options.time,
                                               state,
                                               sounds_};
                drawn = raster::draw_custom(renderer_name, context);
            }
            if (!drawn && options.custom_placeholders) {
                const rgba outline{.6f, .7f, .95f, .6f * c.alpha};
                const float t = 1.f / gs;
                cv.fill({c.bounds.x, c.bounds.y, c.bounds.width, t}, clip, outline);
                cv.fill({c.bounds.x, c.bounds.y + c.bounds.height - t, c.bounds.width, t}, clip, outline);
                cv.fill({c.bounds.x, c.bounds.y, t, c.bounds.height}, clip, outline);
                cv.fill({c.bounds.x + c.bounds.width - t, c.bounds.y, t, c.bounds.height}, clip, outline);
            }
        }
    }
}

}
