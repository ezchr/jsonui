#pragma once

#include <jsonui/frame.hpp>
#include <jsonui/image.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace jsonui {

enum class game_mode : std::uint8_t { survival, creative, adventure, spectator };

struct mob_effect {
    std::uint32_t id = 0; // vanilla effect id (10 regeneration, 17 hunger, 19 poison, 20 wither...)
    std::string icon;     // texture, e.g. "textures/ui/speed_effect"
    int duration_ticks = 0;
    bool infinite = false;
    bool ambient = false;
};

struct mount_state {
    float health = 0, max_health = 0, last_health = 0;
    int hurt_ticks = 0;
    bool regeneration = false;
    float jump_charge = 0; // 0..1
    bool can_jump = false, can_dash = false, dash_cooldown = false;
};

// Game state read by the game's native custom renderers ("renderer" controls). Values mirror the
// player and world fields those renderers consume; defaults describe a healthy survival player.
struct hud_state {
    bool player_present = true;
    bool classic_ui = true; // desktop (Classic) layout: status rows grow upwards
    bool hardcore = false;
    bool hide_gui = false, first_person = true;
    bool show_health = true, show_hunger = true, show_crosshair = true;
    game_mode mode = game_mode::survival;
    float health = 20, max_health = 20, previous_health = 20, absorption = 0;
    int hurt_ticks = 0;
    float freeze = 0;
    int armor = 0;
    int food = 20;
    float saturation = 5;
    int air = 300, max_air = 300;
    bool breathing = true;
    std::vector<mob_effect> effects;
    std::optional<mount_state> vehicle;
    float vignette = 0; // 0..1 darkness at the edges
    // Touch controls: progress_indicator_renderer draws the interaction ring around the touch point,
    // filling with the block-breaking progress; progress bars switch to their touch variant.
    bool touch = false;
    bool show_touch_indicator = true, free_aim = false, aiming_bow = false;
    bool interact_held = false, hit_in_range = false;
    float break_progress = 0; // 0..1
    int touch_dpi = 0;
    float pointer_x = 0, pointer_y = 0; // GUI units
    // Menu content.
    std::string player_name;
    std::optional<std::int64_t> trial_ticks;
    std::vector<std::string> splashes;
    std::uint64_t splash_seed = 0;
    std::vector<std::string> credits;
    std::vector<std::string> debug_lines;
};

// Supplies pixels for renderers that show game-rendered content: item icons
// (inventory_item_renderer), player/mob previews (paper_doll_renderer, live_player_renderer...),
// profile pictures, panoramas, banners, structures. Return null to leave the control empty.
using host_image_provider =
    std::function<std::shared_ptr<const image>(const control&, std::string_view renderer)>;

}
