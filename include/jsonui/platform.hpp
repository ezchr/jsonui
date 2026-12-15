#pragma once

#include <jsonui/detail/JsonUi.hpp>
#include <string_view>

namespace jsonui {

// Device profiles for the native `$variables` the game injects into every definition scope
// (e.g. `$desktop_screen`, `$touch`, the safe-zone sizes). Pack `_global_variables.json` values are
// layered first and these native values override them, as in the game. Screen-specific variables
// supplied by individual screen controllers (titles, forced tab indices...) are not part of a profile.
enum class platform {
    windows_desktop, // Classic UI profile, keyboard and mouse
    windows_gamepad, // Classic UI profile driven by a controller
    pocket_phone,    // Pocket UI profile, touch
    pocket_tablet,   // Pocket UI profile, touch, larger screen
    xbox,            // Console, classic layout, controller, TV safe zone
    playstation,
    switch_console,
    education // Windows Education Edition
};

engine::Vars native_variables(platform profile);
std::string_view platform_name(platform profile) noexcept;
bool parse_platform(std::string_view name, platform& out) noexcept;

}
