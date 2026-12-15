#include <jsonui/platform.hpp>

#include <array>
#include <utility>

namespace jsonui {
namespace {
using V = json::Value;

V pair(V a, V b) {
    auto out = V::MakeArray();
    out.Push(std::move(a));
    out.Push(std::move(b));
    return out;
}

V text(const char* s) {
    return V(std::string(s));
}

struct Traits {
    bool pocket = false, touch = false, mouse = true, gamepad = false, console = false;
    bool windows = true, android = false, ios = false, xbox = false, ps = false, nx = false, edu = false;
    bool bigScreen = false;
    float safeX = 0, safeY = 0; // GUI units reserved on each side
};

Traits traits(platform p) {
    Traits t;
    switch (p) {
    case platform::windows_desktop:
        break;
    case platform::windows_gamepad:
        t.mouse = false;
        t.gamepad = true;
        break;
    case platform::pocket_phone:
    case platform::pocket_tablet:
        t.pocket = t.touch = t.android = true;
        t.mouse = t.windows = false;
        t.bigScreen = p == platform::pocket_tablet;
        break;
    case platform::xbox:
        t.console = t.gamepad = t.xbox = t.bigScreen = true;
        t.mouse = false;
        t.safeX = 9;
        t.safeY = 5;
        break;
    case platform::playstation:
        t.console = t.gamepad = t.ps = t.bigScreen = true;
        t.mouse = t.windows = false;
        t.safeX = 9;
        t.safeY = 5;
        break;
    case platform::switch_console:
        t.console = t.gamepad = t.nx = true;
        t.touch = true;
        t.mouse = t.windows = false;
        break;
    case platform::education:
        t.edu = true;
        break;
    }
    return t;
}

constexpr std::array<std::pair<platform, std::string_view>, 8> names{{
    {platform::windows_desktop, "windows_desktop"},
    {platform::windows_gamepad, "windows_gamepad"},
    {platform::pocket_phone, "pocket_phone"},
    {platform::pocket_tablet, "pocket_tablet"},
    {platform::xbox, "xbox"},
    {platform::playstation, "playstation"},
    {platform::switch_console, "switch"},
    {platform::education, "education"},
}};
}

std::string_view platform_name(platform profile) noexcept {
    for (const auto& [p, n] : names)
        if (p == profile)
            return n;
    return "windows_desktop";
}

bool parse_platform(std::string_view name, platform& out) noexcept {
    for (const auto& [p, n] : names)
        if (n == name) {
            out = p;
            return true;
        }
    if (name == "desktop") {
        out = platform::windows_desktop;
        return true;
    }
    if (name == "pocket" || name == "mobile") {
        out = platform::pocket_phone;
        return true;
    }
    if (name == "console") {
        out = platform::xbox;
        return true;
    }
    return false;
}

engine::Vars native_variables(platform profile) {
    const Traits t = traits(profile);
    engine::Vars v;
    const auto flag = [&](const char* name, bool value) {
        v.insert_or_assign(name, V(value));
    };

    // UI profile (Classic vs Pocket) and input.
    flag("$desktop_screen", !t.pocket);
    flag("$pocket_screen", t.pocket);
    flag("$pocket", t.pocket);
    flag("$pocket_edition", t.pocket);
    flag("$touch", t.touch);
    flag("$mouse", t.mouse);
    flag("$game_pad", t.gamepad);
    flag("$gamepad_and_mouse", false);
    flag("$gamepad_supported", true);
    flag("$keyboard_and_mouse_supported", !t.console || t.xbox);
    flag("$touch_supported", t.touch);
    flag("$vibration_supported", t.gamepad || t.pocket);
    flag("$is_large_button", t.pocket || t.console);

    // Platform identity.
    flag("$win10_edition", t.windows && !t.console);
    flag("$is_desktop", !t.pocket && !t.console);
    flag("$is_console", t.console);
    flag("$console_edition", t.console);
    flag("$education_edition", t.edu);
    flag("$osx_edition", false);
    flag("$build_platform_UWP", false);
    flag("$is_android", t.android);
    flag("$is_ios", t.ios);
    flag("$apple_os", t.ios);
    flag("$google_os", t.android);
    flag("$microsoft_os", t.windows);
    flag("$ms_platform", t.windows);
    flag("$xbox_one", t.xbox);
    flag("$is_ps4", false);
    flag("$is_ps5", t.ps);
    flag("$nx_os", t.nx);
    flag("$fire_tv", false);
    flag("$gear_vr", false);
    flag("$oculus_rift", false);
    flag("$psvr", false);
    flag("$is_holographic", false);
    flag("$is_mobile_vr", false);
    flag("$is_reality_mode", false);
    flag("$is_chromebook", false);
    flag("$is_win10_arm", false);
    flag("$is_windows_10_mobile", false);
    flag("$is_settopbox", false);
    flag("$is_big_screen", t.bigScreen);
    flag("$is_living_room_mode", false);
    flag("$is_low_memory_device", false);
    flag("$thirdpartyconsole", t.ps || t.nx);
    flag("$trial", false);

    // Build flavour.
    flag("$is_publish", true);
    flag("$is_preview_app", false);
    flag("$beta_build", false);
    flag("$pre_release", false);
    flag("$creator_build", false);
    flag("$vscode", false);
    flag("$built_with_ore_ui_docs_and_tests", false);
    flag("$is_editor_mode_enabled", false);
    flag("$is_editor_playtest_roundtrip", false);
    flag("$test_infrastructure_disabled", true);

    // Feature availability.
    flag("$is_realms_enabled", !t.edu);
    flag("$is_store_enabled", !t.edu);
    flag("$store_disabled", t.edu);
    flag("$marketplace_not_disabled", !t.edu);
    flag("$is_xboxlive_enabled", true);
    flag("$is_premium_enabled", true);
    flag("$is_multiplayer_enabled", true);
    flag("$is_packs_enabled", true);
    flag("$is_seeds_enabled", true);
    flag("$is_server_enabled", !t.edu);
    flag("$is_global_texture_packs_visible", true);
    flag("$is_dynamic_textures_platform_supported", true);
    flag("$is_improve_input_response_platform_supported", t.windows);
    flag("$realms_pack_feature_enabled", true);
    flag("$screen_transitions_enabled", true);
    flag("$use_animation", true);
    flag("$file_picking_supported", !t.console);
    flag("$image_picking_not_supported", t.console);
    flag("$supports_clipboard_set", true);
    flag("$supports_share", t.pocket);
    flag("$supports_xbl_achievements", true);
    flag("$supports_add_friend", true);
    flag("$supports_user_configured_safezone", t.console);
    flag("$supports_cross_platform_play_toggle", t.console);
    flag("$supports_hand_controllers", false);
    flag("$supports_flite_tts", false);
    flag("$platform_tts_exists", true);
    flag("$supports_launching_legacy_version", false);
    flag("$supports_legacy_worlds", false);
    flag("$legacy_worlds_share_storage", false);
    flag("$legacy_worlds_supports_migration", false);
    flag("$auto_fetch_legacy_worlds", false);
    flag("$can_quit", !t.console && !t.pocket);
    flag("$can_splitscreen", t.console);
    flag("$can_swap_vr_mode", false);
    flag("$is_secondary_client", false);
    flag("$world_archive_support", true);
    flag("$screenshot_file_system", true);
    flag("$storage_location_switch_enabled", t.android);
    flag("$multiplayer_requires_live_gold", false);
    flag("$requires_xbl_signin_to_play", false);
    flag("$device_must_be_removed_for_xbl_signin", false);
    flag("$hide_xbox_live_icon", false);
    flag("$compress_hud_width", false);
    flag("$is_sidebar_navigation_enabled", false);
    flag("$content_cards_enabled", false);
    flag("$settings_spatial_pattern_fix_enabled", true);
    flag("$include_migrated_json_ui_settings_tabs", false);
    flag("$use_normalized_font_size", false);
    flag("$new_video_settings", true);
    flag("$dynamic_window", t.windows && !t.console);
    flag("$show_fullscreen_toggle", t.windows && !t.console);
    flag("$data_support", true);
    flag("$local_world_upload", false);

    // Section toggles the native screen controllers publish as globals.
    flag("$ignore_edu_pause", !t.edu);
    flag("$ignore_3rd_party_servers", t.edu);
    flag("$ignore_add_servers", t.edu);
    flag("$ignore_controller_layout", false);
    flag("$ignore_creator_section", false);
    flag("$ignore_global_resources_section", false);
    flag("$ignore_storage_section", t.console);
    flag("$ignore_profile_sign_out_button", false);
    flag("$ignore_profile_sso_toggle", true);
    flag("$ignore_profile_switch_account_button", !t.console);
    flag("$ignore_coin_purchase_spinner", false);
    flag("$ignore_page_description", false);
    flag("$ignore_search_result_info_panel", false);

    // Safe zone: two-axis sizes for the four buffers around screen content.
    const auto px = [](float n) {
        return V(std::to_string(static_cast<int>(n)) + "px");
    };
    v.insert_or_assign("$top_vertical_safezone_size", pair(text("100%"), px(t.safeY)));
    v.insert_or_assign("$bottom_vertical_safezone_size", pair(text("100%"), px(t.safeY)));
    v.insert_or_assign("$left_horizontal_safezone_size", pair(px(t.safeX), text("100%")));
    v.insert_or_assign("$right_horizontal_safezone_size", pair(px(t.safeX), text("100%")));

    // Chat and text settings at their option-screen defaults.
    v.insert_or_assign("$chat_font_type", text("default"));
    v.insert_or_assign("$chat_font_scale_factor", V(1.0));
    v.insert_or_assign("$chat_line_spacing", V(1.0));
    v.insert_or_assign("$modal_dialog_popup_size", text(t.pocket ? "large" : "medium"));
    return v;
}

}
