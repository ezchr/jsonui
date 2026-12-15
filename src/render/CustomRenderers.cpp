#include "CustomRenderers.hpp"

#include <jsonui/detail/LabelStyle.hpp>
#include <jsonui/localization.hpp>
#include <jsonui/sprite.hpp>

#include <qrcodegen.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <numbers>
#include <ranges>
#include <span>

namespace jsonui::raster {
namespace {

constexpr int icons_per_row = 10, icon_pitch = 8, row_pitch = 10, max_icons = 4096;
constexpr float icon_size = 9;

// ---- small property helpers -------------------------------------------------------------------

const value* field(const control& c, std::string_view key) {
    if (key.starts_with('#'))
        if (const auto* v = c.property_bag.Find(key))
            return v;
    return c.properties.Find(key);
}

bool flag_of(const control& c, std::string_view key, bool fallback = false) {
    const auto* v = field(c, key);
    if (!v)
        return fallback;
    if (v->IsBool())
        return v->BoolOr();
    if (v->IsNumber())
        return v->NumberOr() != 0;
    return fallback;
}

double number_of(const control& c, std::string_view key, double fallback = 0) {
    const auto* v = field(c, key);
    return v && v->IsNumber() && std::isfinite(v->NumberOr()) ? v->NumberOr() : fallback;
}

std::string string_of(const control& c, std::string_view key, std::string_view fallback = {}) {
    const auto* v = field(c, key);
    return v && v->IsString() ? v->StringOrEmpty() : std::string(fallback);
}

rgba color_or(const control& c, std::string_view key, rgba fallback) {
    const auto* v = field(c, key);
    return v ? color_of(v) : fallback;
}

int points(float value) {
    if (!std::isfinite(value) || value <= 0)
        return 0;
    return static_cast<int>(
        std::min(std::ceil(static_cast<double>(value)), double{std::numeric_limits<int>::max()}));
}

constexpr int slots_for(int value) {
    return value / 2 + value % 2;
}

bool effect_active(const hud_state& h, std::uint32_t id) {
    return std::ranges::any_of(h.effects | std::views::take(256), [&](const mob_effect& e) {
        return e.id == id && (e.infinite || e.duration_ticks != 0);
    });
}

std::uint64_t ticks(double seconds) {
    if (!(seconds >= 0) || seconds >= 9e17)
        return 0;
    return static_cast<std::uint64_t>(seconds * 20.0);
}

// ---- drawing helpers --------------------------------------------------------------------------

bool sprite(custom_context& c, std::string_view texture, rect dst, rgba tint = {}) {
    if (!c.resources)
        return false;
    const auto pixels = c.resources->pixels(texture);
    if (!pixels)
        return false;
    tint.a *= c.node.alpha;
    c.cv.textured(dst, {0, 0, static_cast<float>(pixels->width), static_cast<float>(pixels->height)}, *pixels,
                  c.clip, tint, false, false);
    return true;
}

void sprite_region(custom_context& c, std::string_view texture, rect dst, float u0, float u1) {
    if (!c.resources)
        return;
    const auto pixels = c.resources->pixels(texture);
    if (!pixels || dst.width <= 0)
        return;
    const float w = static_cast<float>(pixels->width);
    c.cv.textured(dst, {u0 * w, 0, (u1 - u0) * w, static_cast<float>(pixels->height)}, *pixels, c.clip,
                  {1, 1, 1, c.node.alpha}, false, false);
}

void fill(custom_context& c, rect dst, rgba color) {
    color.a *= c.node.alpha;
    c.cv.fill(dst, c.clip, color);
}

void text(custom_context& c, std::string_view content, float x, float y, const text_style& style) {
    if (!c.fonts)
        return;
    const auto layout = c.fonts->layout(content, style);
    for (const auto& q : layout.quads) {
        const rect dst{x + q.dst.x, y + q.dst.y, q.dst.width, q.dst.height};
        if (q.kind == glyph_kind::solid) {
            c.cv.fill(dst, c.clip, unpack(q.color));
            continue;
        }
        if (const auto* page = c.fonts->page(q.page))
            c.cv.textured(dst, q.src, *page, c.clip, unpack(q.color), q.kind != glyph_kind::bitmap, false,
                          q.kind == glyph_kind::sdf        ? sample_mode::sdf
                          : q.kind == glyph_kind::coverage ? sample_mode::coverage
                                                           : sample_mode::color);
    }
}

text_style style_of(const custom_context& c) {
    auto style = detail::label_style(c.node.properties);
    style.color = detail::label_color(c.node.properties.Find("color"), c.node.alpha);
    style.gui_scale = c.cv.gs;
    style.time = c.time;
    return style;
}

std::string localized(const custom_context& c, std::string_view key, std::string argument) {
    const std::string arguments[]{std::move(argument)};
    const auto lookup = [&](std::string_view k) {
        return c.resources ? c.resources->localize(k) : std::string(k);
    };
    return format_localized(lookup(key), arguments, lookup);
}

// ---- HUD status rows (hearts, armor, hunger, bubbles, horse jump, dash) -----------------------

bool hearts(custom_context& c, bool mount) {
    const auto* h = c.hud;
    if (!h)
        return true;
    // max, now, previous, absorption, hurt, variant, regeneration
    std::array<int, 7> s{};
    bool regeneration = false;
    int extra = 0;
    const bool player = h->player_present;
    if (mount) {
        if (!player || !h->vehicle)
            return true;
        const auto& v = *h->vehicle;
        s = {std::min(200, points(v.max_health)),
             points(v.health),
             points(v.last_health),
             0,
             v.hurt_ticks,
             0,
             0};
        regeneration = v.regeneration;
        const bool creative = h->mode == game_mode::creative, air = h->air < h->max_air;
        extra = h->classic_ui ? (creative ? 16 : (air ? -10 : 0)) : (creative ? 0 : (air ? 20 : 10));
    } else {
        if (player) {
            const int variant = effect_active(*h, 19) || effect_active(*h, 25) ? 1
                                : effect_active(*h, 20)                        ? 2
                                : std::abs(h->freeze - 1.f) <= 1.2e-7f         ? 3
                                                                               : 0;
            s = {points(h->max_health),
                 points(h->health),
                 points(h->previous_health),
                 points(h->absorption),
                 h->hurt_ticks,
                 variant,
                 0};
            regeneration = effect_active(*h, 10);
            s[6] = regeneration;
            c.state.last_hearts = s;
            c.state.last_tick = ticks(c.time);
        }
        if (!h->show_health || !c.state.last_hearts)
            return true;
        s = *c.state.last_hearts;
        regeneration = s[6] != 0;
    }
    auto [max, now, previous, absorption, hurt, variant, unused] = s;
    (void)unused;
    now = std::min(now, max);
    previous = std::min(previous, max);
    const int count_hearts = mount ? max / 2 : slots_for(max);
    const int n = static_cast<int>(
        std::min<std::int64_t>(max_icons, std::int64_t{count_hearts} + slots_for(absorption)));
    const auto tick = mount ? ticks(c.time) : c.state.last_tick;
    const int wave = regeneration ? static_cast<int>(tick % (static_cast<std::uint64_t>(max) + 5)) : -1;
    std::mt19937 random{static_cast<std::uint32_t>(tick) * 312871u};
    std::vector<rect> positions(static_cast<std::size_t>(n));
    float ox = c.node.bounds.x, oy = c.node.bounds.y;
    if (mount) {
        ox = std::trunc(ox);
        oy = std::trunc(oy);
    }
    for (int i = n - 1; i >= 0; --i) {
        const int jitter = now <= 4 ? static_cast<int>(random() & 1u) - 1 : 0;
        const int y = (h->classic_ui ? -row_pitch : row_pitch) * (i / icons_per_row) + extra + jitter +
                      (i == wave ? 2 : 0);
        const int col = i % icons_per_row;
        positions[static_cast<std::size_t>(i)] = {
            ox + static_cast<float>(mount ? -icon_pitch * (col + 1) : icon_pitch * col),
            oy + static_cast<float>(y), icon_size, icon_size};
    }
    static constexpr std::array<std::string_view, 20> player_sprites{"heart_background",
                                                                     "heart_blink",
                                                                     "heart",
                                                                     "poison_heart",
                                                                     "wither_heart",
                                                                     "freeze_heart",
                                                                     "heart_flash",
                                                                     "poison_heart_flash",
                                                                     "wither_heart_flash",
                                                                     "freeze_heart_flash",
                                                                     "heart_half",
                                                                     "poison_heart_half",
                                                                     "wither_heart_half",
                                                                     "freeze_heart_half",
                                                                     "heart_flash_half",
                                                                     "poison_heart_flash_half",
                                                                     "wither_heart_flash_half",
                                                                     "freeze_heart_flash_half",
                                                                     "absorption_heart",
                                                                     "absorption_heart_half"};
    static constexpr std::array<std::string_view, 6> mount_sprites{
        "heart_background", "heart_blink",       "horse_heart",
        "horse_heart_half", "horse_heart_flash", "horse_heart_flash_half"};
    const std::string folder = !mount && h->hardcore ? "textures/ui/hardcore/" : "textures/ui/";
    const auto path = [&](int index) {
        return folder + std::string(mount ? mount_sprites[static_cast<std::size_t>(index)]
                                          : player_sprites[static_cast<std::size_t>(index)]);
    };
    const bool flash = hurt >= 10 && ((hurt / 3) % 2);
    for (const auto& pos : positions)
        sprite(c, path(flash ? 1 : 0), pos);
    const auto layer = [&](int start, int amount, int full, int half) {
        if (start >= n)
            return;
        const int count = std::min(amount / 2, n - start);
        for (int i = 0; i < count; ++i)
            sprite(c, path(full), positions[static_cast<std::size_t>(start + i)]);
        if (amount % 2 && start + count < n)
            sprite(c, path(half), positions[static_cast<std::size_t>(start + count)]);
    };
    if (flash)
        layer(0, previous, mount ? 4 : 6 + variant, mount ? 5 : 14 + variant);
    layer(count_hearts, absorption, variant == 2 ? 4 : 18, variant == 2 ? 12 : 19);
    layer(0, now, 2 + variant, mount ? 3 : 10 + variant);
    return true;
}

enum class bar_kind { armor, hunger, bubbles, jump, dash };

void shake(custom_state& state, bool active) {
    for (auto& y : state.shake)
        y = active ? static_cast<int>(state.rng() & 1u) - 1 : 0;
}

bool status_bar(custom_context& c, bar_kind kind) {
    const auto* h = c.hud;
    if (!h)
        return true;
    ++c.state.updates;
    if (!h->player_present)
        return true;
    const auto& b = c.node.bounds;
    if (kind == bar_kind::jump || kind == bar_kind::dash) {
        if (!h->vehicle || !(kind == bar_kind::jump ? h->vehicle->can_jump : h->vehicle->can_dash))
            return true;
        if (kind == bar_kind::dash && h->vehicle->dash_cooldown) {
            sprite(c, "textures/ui/dash_cooldown", b);
            return true;
        }
        if (!(b.width > 0))
            return true;
        const float charge = std::isfinite(h->vehicle->jump_charge) ? h->vehicle->jump_charge : 0.f;
        const float filled = std::trunc(std::clamp(charge, 0.f, 1.f) * b.width), ratio = filled / b.width;
        sprite_region(c, "textures/ui/horse_jump_full", {b.x, b.y, filled, b.height}, 0, ratio);
        sprite_region(c, "textures/ui/horse_jump_empty", {b.x + filled, b.y, b.width - filled, b.height},
                      ratio, 1);
        return true;
    }
    int full = 0, half = 0, empty = 0, offset = 0;
    std::array<std::string_view, 3> paths{};
    if (kind == bar_kind::armor) {
        const auto total = std::int64_t{points(h->max_health)} +
                           (flag_of(c.node, "#use_heart_offset", true) ? points(h->absorption) : 0);
        const int count = static_cast<int>(total / 2), slots = std::min(count, icons_per_row);
        offset = static_cast<int>(std::min<std::int64_t>(max_icons, (std::int64_t{count} + 9) / 10)) *
                 (h->classic_ui ? -row_pitch : row_pitch);
        const int armor = std::clamp(h->armor, 0, 20);
        full = std::min(armor / 2, slots);
        half = full < slots ? armor % 2 : 0;
        empty = slots - full - half;
        paths = {"armor_full", "armor_half", "armor_empty"};
    } else if (kind == bar_kind::hunger) {
        const int hunger = std::clamp(h->food, 0, 20);
        full = hunger / 2;
        half = hunger % 2;
        empty = icons_per_row;
        shake(c.state, h->saturation <= 0 &&
                           c.state.updates % (3ull * static_cast<unsigned>(std::max(h->food, 0)) + 1) == 0);
        if (!h->show_hunger)
            return true;
        paths = effect_active(*h, 17)
                    ? std::array<std::string_view, 3>{"hunger_effect_full", "hunger_effect_half",
                                                      "hunger_effect_background"}
                    : std::array<std::string_view, 3>{"hunger_full", "hunger_half", "hunger_background"};
    } else {
        if (h->max_air <= 0 || (h->breathing && h->air >= h->max_air) || h->mode == game_mode::creative ||
            h->mode == game_mode::spectator) {
            c.state.pop_ready = true;
            return true;
        }
        if (h->air >= h->max_air)
            full = 10;
        else if (h->air > 0) {
            full = std::clamp(static_cast<int>(std::ceil((double(h->air) - 2) * 10 / h->max_air)), 0, 10);
            half = !h->breathing && full < 10 &&
                   static_cast<int>(std::ceil(double(h->air) * 10 / h->max_air)) != full;
        }
        empty = 10 - full - half;
        if (half && c.state.pop_ready)
            c.sounds.push_back({"hud.bubble.pop", .5f + .1f * static_cast<float>(std::max(empty - 2, 0)),
                                1.f + .1f * static_cast<float>(std::max(empty - 4, 0)), c.node.path});
        c.state.pop_ready = !half;
        shake(c.state, empty == 10);
        paths = {"bubble", "bubble_pop", "bubble_empty"};
    }
    const auto group = [&](int first, int count, std::size_t which) {
        for (int k = first; k < first + count; ++k) {
            const int x = kind == bar_kind::armor ? icon_pitch * k : -icon_pitch * (k + 1);
            sprite(c, "textures/ui/" + std::string(paths[which]),
                   {b.x + static_cast<float>(x),
                    b.y + static_cast<float>(offset +
                                             c.state.shake[static_cast<std::size_t>(std::clamp(k, 0, 9))]),
                    icon_size, icon_size});
        }
    };
    if (kind == bar_kind::hunger)
        group(0, empty, 2);
    group(0, full, 0);
    group(full, half, 1);
    if (kind != bar_kind::hunger)
        group(full + half, empty, 2);
    return true;
}

// ---- other HUD renderers ----------------------------------------------------------------------

bool cursor(custom_context& c) {
    const auto* h = c.hud;
    if (!h || h->hide_gui || !h->first_person || !h->player_present || !h->show_crosshair ||
        h->mode == game_mode::spectator || !c.resources)
        return true;
    const auto pixels = c.resources->pixels("textures/ui/cross_hair");
    if (!pixels)
        return true;
    const auto& vp = c.scene.viewport;
    const rect dst{std::trunc((vp.width - c.node.bounds.width) * .5f),
                   std::trunc((vp.height - c.node.bounds.height) * .5f), 16, 16};
    c.cv.invert(dst, {0, 0, static_cast<float>(pixels->width), static_cast<float>(pixels->height)}, *pixels,
                c.clip);
    return true;
}

bool vignette(custom_context& c) {
    const float strength = c.hud ? std::clamp(c.hud->vignette, 0.f, 1.f) : 0.f;
    if (strength <= 0)
        return true;
    const auto& vp = c.scene.viewport;
    const auto box = intersect(c.cv.snap({0, 0, vp.width, vp.height}), c.clip);
    for (int y = box.y0; y < box.y1; ++y)
        for (int x = box.x0; x < box.x1; ++x) {
            const float nx = (static_cast<float>(x) + .5f) / (vp.width * c.cv.gs) * 2 - 1;
            const float ny = (static_cast<float>(y) + .5f) / (vp.height * c.cv.gs) * 2 - 1;
            const float edge = std::clamp(
                (std::max(std::abs(nx), std::abs(ny)) + (nx * nx + ny * ny) * .25f - .55f) / .7f, 0.f, 1.f);
            blend(c.cv.img.rgba.data() + (std::size_t(y) * std::size_t(c.cv.img.width) + std::size_t(x)) * 4,
                  0, 0, 0, edge * strength * c.node.alpha);
        }
    return true;
}

bool progress_bar(custom_context& c) {
    const bool storage = flag_of(c.node, "is_storage_bar"), durability = flag_of(c.node, "is_durability");
    const bool touch = c.hud && c.hud->touch;
    if (!flag_of(c.node,
                 !storage && (touch || durability) ? "#touch_progress_bar_visible" : "#progress_bar_visible"))
        return true;
    const double total = number_of(c.node, "#progress_bar_total_amount"),
                 current = number_of(c.node, "#progress_bar_current_amount");
    const float r = total > 0 ? static_cast<float>(std::clamp(current / total, 0.0, 1.0)) : 0.f;
    const bool shadow = flag_of(c.node, "drop_shadow");
    constexpr float inset = 1;
    const auto& b = c.node.bounds;
    const float w = b.width + (shadow ? inset : 0), h = b.height + (shadow ? inset : 0);
    const float gs = c.cv.gs;
    const auto snapped = [&](double v) {
        return static_cast<float>(std::trunc(v * gs) / gs);
    };
    const auto rectangle = [&](float rw, float rh, rgba tint) {
        const float x0 = snapped(b.x), y0 = snapped(b.y), x1 = snapped(double(b.x) + rw),
                    y1 = snapped(double(b.y) + rh);
        fill(c, {x0, y0, x1 - x0, y1 - y0}, tint);
    };
    if (shadow)
        rectangle(w, h, {0, 0, 0, 1});
    auto primary = color_or(c.node, "primary_color", {0, 1, 0, 1});
    auto secondary = color_or(c.node, "secondary_color", {.3f, .3f, .3f, 1});
    if (durability) {
        primary = {std::min(1.f, 2.f * (1.f - r)), std::min(1.f, 2.f * r), 0.f, 1.f};
        secondary = {0, 0, 0, 1};
    }
    if (storage && r == 1)
        primary = color_or(c.node, "full_storage_color", primary);
    primary.a = secondary.a = 1;
    const float available = w - inset;
    const float filled = storage                          ? std::min(w, std::floor((w - 1.f) * r + 1.f))
                         : flag_of(c.node, "round_value") ? std::ceil(r * w)
                                                          : std::floor(r * w);
    rectangle(available, h - inset, secondary);
    rectangle(std::min(available, filled), h - inset, primary);
    return true;
}

// Fills a regular 24-gon of radius `radius` centred on (cx, cy), minus a concentric hole of
// radius * hole, the shape of the game's touch indicator mask.
void polygon_ring(custom_context& c, float cx, float cy, float radius, float hole, rgba color) {
    constexpr int segments = 24;
    constexpr float wedge = 2 * std::numbers::pi_v<float> / segments;
    const auto box = intersect(c.cv.snap({cx - radius, cy - radius, radius * 2, radius * 2}), c.clip);
    const float gs = c.cv.gs;
    const auto inside = [&](float dx, float dy, float r) {
        const float distance = std::hypot(dx, dy);
        if (distance > r)
            return false;
        float angle = std::atan2(dy, dx);
        if (angle < 0)
            angle += 2 * std::numbers::pi_v<float>;
        const float local = std::fmod(angle, wedge) - wedge / 2;
        return distance * std::cos(local) <= r * std::cos(wedge / 2);
    };
    for (int y = box.y0; y < box.y1; ++y)
        for (int x = box.x0; x < box.x1; ++x) {
            const float dx = (static_cast<float>(x) + .5f) / gs - cx,
                        dy = (static_cast<float>(y) + .5f) / gs - cy;
            if (!inside(dx, dy, radius) || (hole > 0 && inside(dx, dy, radius * hole)))
                continue;
            blend(c.cv.img.rgba.data() + (std::size_t(y) * std::size_t(c.cv.img.width) + std::size_t(x)) * 4,
                  color.r, color.g, color.b, color.a * c.node.alpha);
        }
}

// The touch interaction ring around the finger; it fades in while interact is held and fills with
// the block-breaking progress.
bool progress_indicator(custom_context& c) {
    if (!c.hud)
        return true;
    const auto& h = *c.hud;
    const float progress = std::isfinite(h.break_progress) ? std::clamp(h.break_progress, 0.f, 1.f) : 0.f;
    if (h.hide_gui || !h.show_touch_indicator || !h.free_aim || h.aiming_bow)
        return true;
    c.state.indicator_fade = std::clamp(c.state.indicator_fade + (h.interact_held ? .02f : -.04f), 0.f, 1.f);
    if (!c.state.indicator_fade && !progress)
        return true;
    constexpr float inner = .95f;
    const float mesh_radius =
        std::min(40.f, static_cast<float>(std::max(0, h.touch_dpi)) * .472440f * .333300f);
    const float scale = c.cv.gs;
    if (!mesh_radius || !(scale > 0) || !std::isfinite(h.pointer_x) || !std::isfinite(h.pointer_y))
        return true;
    const float radius = 3.5f * mesh_radius / scale;
    const rgba color{1, 1, 1, c.state.indicator_fade * (h.hit_in_range ? .8f : .4f)};
    polygon_ring(c, h.pointer_x, h.pointer_y, radius, inner, color);
    if (progress > 0)
        polygon_ring(c, h.pointer_x, h.pointer_y, radius * inner * (.5f + .5f * progress), 0, color);
    return true;
}

bool mob_effects(custom_context& c) {
    if (!c.hud || c.hud->hide_gui)
        return true;
    float y = c.node.bounds.y;
    const float x = c.node.bounds.x + c.node.bounds.width - 24;
    for (const auto& e : c.hud->effects | std::views::take(256)) {
        if (e.icon.empty())
            continue;
        sprite(c,
               e.ambient ? "textures/ui/hud_mob_ambient_effect_background"
                         : "textures/ui/hud_mob_effect_background",
               {x, y, 24, 24});
        const bool blink = !e.ambient && !e.infinite && e.duration_ticks < 200;
        const float alpha =
            blink ? std::clamp(static_cast<float>(e.duration_ticks) / 200.f +
                                   .3f * static_cast<float>(std::cos(static_cast<double>(e.duration_ticks) *
                                                                     std::numbers::pi / 5)),
                               0.f, 1.f)
                  : 1.f;
        sprite(c, e.icon, {x + 3, y + 3, 18, 18}, {1, 1, 1, alpha});
        y += 25;
    }
    return true;
}

bool hover_text(custom_context& c) {
    const auto content = string_of(c.node, "#hover_text");
    if (content.empty() || !c.fonts)
        return true;
    auto style = style_of(c);
    style.wrap_width = static_cast<float>(number_of(c.node, "hover_text_max_width", 0));
    const auto layout = c.fonts->layout(content, style);
    const rect box{c.node.bounds.x, c.node.bounds.y, layout.width + 8, layout.height + 8};
    fill(c, box, {.06f, 0, .06f, .94f});
    if (c.resources)
        if (auto texture = c.resources->texture("textures/ui/purpleBorder"))
            if (const auto pixels = c.resources->pixels("textures/ui/purpleBorder")) {
                control border = c.node;
                border.bounds = border.clip = box;
                border.properties = value::MakeObject();
                border.properties.Set("keep_ratio", value(false));
                texture->width = pixels->width;
                texture->height = pixels->height;
                for (const auto& quad : sprite_geometry(border, *texture))
                    c.cv.textured(quad.destination, quad.source, *pixels, c.clip, {1, 1, 1, c.node.alpha},
                                  false, false);
            }
    text(c, content, box.x + 4, box.y + 4, style);
    return true;
}

// ---- menu renderers ---------------------------------------------------------------------------

bool background(custom_context& c) {
    fill(c, {0, 0, c.scene.viewport.width, c.scene.viewport.height}, {0, 0, 0, 127.f / 255.f});
    return true;
}

bool trial_time(custom_context& c) {
    if (!c.hud || !c.hud->trial_ticks)
        return true;
    const auto seconds = std::max<std::int64_t>(0, *c.hud->trial_ticks) / 20;
    const auto rest = seconds % 60;
    const auto time = std::to_string(seconds / 60) + (rest < 10 ? ":0" : ":") + std::to_string(rest);
    text(c, localized(c, "trial.pauseScreen.remainingTime", time), c.node.bounds.x, c.node.bounds.y,
         style_of(c));
    return true;
}

bool name_tag(custom_context& c) {
    auto name =
        string_of(c.node, "#playername", c.hud ? std::string_view(c.hud->player_name) : std::string_view{});
    if (name.empty() || !c.fonts)
        return true;
    auto style = style_of(c);
    const auto fg = color_or(c.node, "text_color", {1, 1, 1, 1});
    style.color = pack_color(fg.r, fg.g, fg.b, fg.a * c.node.alpha);
    const auto layout = c.fonts->layout(name, style);
    const float px = std::clamp(static_cast<float>(number_of(c.node, "#x_padding")), 0.f, 4096.f) * .5f;
    const float py = std::clamp(static_cast<float>(number_of(c.node, "#y_padding")), 0.f, 4096.f) * .5f;
    fill(c, {c.node.bounds.x, c.node.bounds.y, layout.width + px * 2, layout.height + py * 2},
         color_or(c.node, "background_color", {0, 0, 0, .25f}));
    text(c, name, c.node.bounds.x + px, c.node.bounds.y + py, style);
    return true;
}

bool debug_screen(custom_context& c) {
    if (!c.hud)
        return true;
    const auto style = style_of(c);
    float y = c.node.bounds.y;
    for (const auto& line : c.hud->debug_lines | std::views::take(256)) {
        if (y >= c.node.bounds.y + c.node.bounds.height)
            break;
        text(c, line, c.node.bounds.x, y, style);
        y += std::max(1.f, c.fonts ? c.fonts->layout(line, style).height : 10.f);
    }
    return true;
}

// Splash text: the yellow, -20 degree, pulsing line on the title logo.
bool splash(custom_context& c) {
    if (!c.hud || c.hud->splashes.empty() || !c.fonts)
        return true;
    if (!c.state.splash) {
        std::mt19937_64 generator(c.hud->splash_seed ^ std::hash<std::string>{}(c.node.path));
        c.state.splash = c.hud->splashes[generator() % c.hud->splashes.size()];
    }
    text_style style;
    style.color = pack_color(1, 1, 0, c.node.alpha);
    style.align = text_align::center;
    style.gui_scale = c.cv.gs;
    const auto layout = c.fonts->layout(*c.state.splash, style);
    if (layout.width <= 0)
        return true;
    const double phase = std::fmod(std::max(0.0, c.time), std::numbers::pi / 7.2257);
    const double sine = std::sin(7.2257 * phase);
    float scale = static_cast<float>(1 + .04 * sine * sine * sine * sine);
    const float available = c.scene.viewport.width * .95f;
    scale = std::min(scale, available / layout.width);
    const float angle = -20.f * std::numbers::pi_v<float> / 180.f;
    const float cs = std::cos(angle), sn = std::sin(angle);
    const float ax = c.node.bounds.x + c.node.bounds.width * .5f,
                ay = c.node.bounds.y + c.node.bounds.height * .5f;
    for (const auto& q : layout.quads) {
        const auto* page = c.fonts->page(q.page);
        if (!page)
            continue;
        const float lx = (q.dst.x - layout.width * .5f) * scale, ly = (q.dst.y - layout.height * .5f) * scale;
        const float ox = ax + lx * cs - ly * sn, oy = ay + lx * sn + ly * cs;
        const float w = q.dst.width * scale, h = q.dst.height * scale;
        c.cv.affine(q.src, *page, c.clip, unpack(q.color), ox, oy, w * cs, w * sn, -h * sn, h * cs,
                    q.kind == glyph_kind::bitmap ? sample_mode::color : sample_mode::coverage);
    }
    return true;
}

// Credits scroll upwards at 20 GUI units per second.
bool credits(custom_context& c) {
    if (!c.hud || c.hud->credits.empty() || !c.fonts)
        return true;
    const auto style = style_of(c);
    float y = c.node.bounds.y + c.node.bounds.height - static_cast<float>(c.time * 20.0);
    for (const auto& line : c.hud->credits) {
        const auto layout = c.fonts->layout(line, style);
        if (y + layout.height >= c.node.bounds.y && y <= c.node.bounds.y + c.node.bounds.height)
            text(c, line, c.node.bounds.x + (c.node.bounds.width - layout.width) * .5f, y, style);
        y += std::max(10.f, layout.height);
    }
    return true;
}

bool qr_code(custom_context& c) {
    const auto content = string_of(c.node, "#qr_code_content");
    if (content.empty() || content.size() > 2953)
        return true;
    if (content != c.state.qr_content) {
        c.state.qr_content = content;
        c.state.qr.reset();
        try {
            const auto code = qrcodegen::QrCode::encodeText(content.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
            image symbol;
            symbol.width = symbol.height = code.getSize();
            symbol.rgba.resize(std::size_t(symbol.width) * std::size_t(symbol.height) * 4);
            for (int y = 0; y < symbol.height; ++y)
                for (int x = 0; x < symbol.width; ++x) {
                    auto* p = symbol.rgba.data() +
                              (std::size_t(y) * std::size_t(symbol.width) + std::size_t(x)) * 4;
                    p[0] = p[1] = p[2] = code.getModule(x, y) ? 0 : 255;
                    p[3] = 255;
                }
            c.state.qr = std::move(symbol);
        } catch (const std::exception&) {
        }
    }
    if (!c.state.qr)
        return true;
    const auto dark = color_or(c.node, "foreground_color", {0, 0, 0, 1});
    const auto light = color_or(c.node, "background_color", {1, 1, 1, 1});
    auto tinted = *c.state.qr;
    for (std::size_t i = 0; i < tinted.rgba.size(); i += 4) {
        const auto& col = tinted.rgba[i] ? light : dark;
        tinted.rgba[i] = static_cast<std::uint8_t>(col.r * 255);
        tinted.rgba[i + 1] = static_cast<std::uint8_t>(col.g * 255);
        tinted.rgba[i + 2] = static_cast<std::uint8_t>(col.b * 255);
    }
    c.cv.textured(c.node.bounds, {0, 0, static_cast<float>(tinted.width), static_cast<float>(tinted.height)},
                  tinted, c.clip, {1, 1, 1, c.node.alpha}, false, false);
    return true;
}

bool animated_gif(custom_context& c) {
    const auto path = string_of(c.node, "#gif_path");
    if (path.empty() || !c.resources)
        return true;
    if (path != c.state.gif_path) {
        c.state.gif_path = path;
        c.state.gif.reset();
        c.state.started = c.time;
        const auto file = c.resources->resolve(path);
        if (file) {
            std::ifstream in(*file, std::ios::binary);
            std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)),
                                             std::istreambuf_iterator<char>());
            c.state.gif = decode_gif(bytes);
        }
    }
    if (!c.state.gif || c.state.gif->frames.empty())
        return true;
    if (flag_of(c.node, "#pause_gif"))
        c.state.started = c.time;
    const auto elapsed =
        static_cast<int>(std::max(0.0, c.time - c.state.started) * 1000) % std::max(1, c.state.gif->total_ms);
    std::size_t index = 0;
    for (int t = elapsed; index + 1 < c.state.gif->frames.size() && t >= c.state.gif->delays_ms[index];
         ++index)
        t -= c.state.gif->delays_ms[index];
    const auto& frame = c.state.gif->frames[index];
    c.cv.textured(c.node.bounds, {0, 0, static_cast<float>(frame.width), static_cast<float>(frame.height)},
                  frame, c.clip, {1, 1, 1, c.node.alpha}, true, false);
    return true;
}

// Renderers whose content comes from the game world (items, models, profile pictures...).
bool host_content(custom_context& c, std::string_view renderer) {
    if (!c.host || !*c.host)
        return false;
    const auto pixels = (*c.host)(c.node, renderer);
    if (!pixels || pixels->empty())
        return false;
    rect dst = c.node.bounds;
    const float scale = std::min(dst.width / static_cast<float>(pixels->width),
                                 dst.height / static_cast<float>(pixels->height));
    const float w = static_cast<float>(pixels->width) * scale, h = static_cast<float>(pixels->height) * scale;
    dst = {dst.x + (dst.width - w) * .5f, dst.y + (dst.height - h) * .5f, w, h};
    c.cv.textured(dst, {0, 0, static_cast<float>(pixels->width), static_cast<float>(pixels->height)}, *pixels,
                  c.clip, {1, 1, 1, c.node.alpha}, renderer != "inventory_item_renderer", false);
    return true;
}

}

bool draw_custom(std::string_view r, custom_context& c) {
    if (r == "heart_renderer")
        return hearts(c, false);
    if (r == "horse_heart_renderer")
        return hearts(c, true);
    if (r == "armor_renderer")
        return status_bar(c, bar_kind::armor);
    if (r == "hunger_renderer")
        return status_bar(c, bar_kind::hunger);
    if (r == "bubbles_renderer")
        return status_bar(c, bar_kind::bubbles);
    if (r == "horse_jump_renderer")
        return status_bar(c, bar_kind::jump);
    if (r == "dash_renderer")
        return status_bar(c, bar_kind::dash);
    if (r == "cursor_renderer")
        return cursor(c);
    if (r == "vignette_renderer")
        return vignette(c);
    if (r == "progress_bar_renderer")
        return progress_bar(c);
    if (r == "progress_indicator_renderer")
        return progress_indicator(c);
    if (r == "mob_effects_renderer")
        return mob_effects(c);
    if (r == "hover_text_renderer")
        return hover_text(c);
    if (r == "background_renderer")
        return background(c);
    if (r == "trial_time_renderer")
        return trial_time(c);
    if (r == "name_tag_renderer")
        return name_tag(c);
    if (r == "debug_screen_renderer")
        return debug_screen(c);
    if (r == "splash_text_renderer")
        return splash(c);
    if (r == "credits_renderer")
        return credits(c);
    if (r == "qr_code_renderer")
        return qr_code(c);
    if (r == "animated_gif_renderer")
        return animated_gif(c);
    return host_content(c, r);
}

}
