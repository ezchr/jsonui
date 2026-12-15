#pragma once

#include <jsonui/detail/UiLayout.hpp>
#include <jsonui/frame.hpp>
#include <jsonui/input.hpp>

#include <optional>
#include <unordered_map>

namespace jsonui::detail {

bool edit_allows_newline(const value& props);
input_event edit_event(const frame& scene, const control& node, input_phase phase);
bool directional_toggling_enabled(const control& node);
std::optional<bool> directional_toggle_target(const control& node, std::string_view action);

struct binding_write {
    std::string name;
    std::string collection;
    std::string path;
    int row = -1;
    value data;
};

class widget_state {
  public:
    std::unordered_map<std::string, engine::Vars> properties;
    std::unordered_map<std::string, engine::Vars> overrides;
    std::unordered_map<std::string, engine::ScrollState> scroll_states;
    std::unordered_map<std::string, int> radio_selection;
    std::unordered_map<std::string, std::size_t> cycler_pages;
    std::unordered_map<std::string, int> wheel_selections;

    std::vector<binding_write> apply(const frame& scene, const input_event& event,
                                     const engine::UiServices& services,
                                     std::vector<input_event>* notifications);
    void cycle(const frame& scene, std::string_view action);
    std::vector<std::string> wheel_action(const frame& scene, std::string_view action, input_mode mode);
    void prune(const std::unordered_set<std::string>& previous, const std::unordered_set<std::string>& live);
    void commit_scroll(const std::string& path, const engine::ScrollState& state);
    bool update_scroll(const frame& scene, double dt);
    bool scrolling() const;
    void set(std::string_view path, std::string_view key, value data);
    std::vector<std::string> external_write(std::string_view name, std::string_view collection = {});

  private:
    struct ScrollGesture {
        int pointer = 0;
        bool held = true;
        bool release = false;
        float velocity = 0;
        float target = 0;
        float pending = 0;
        float sampleTime = 0;
        float sample = 0;
        float previousSample = 0, currentSample = 0;

        void advance(float& offset, float range, float overscroll, float dt);
    };

    std::unordered_map<std::string, ScrollGesture> scroll_gestures;
    ScrollGesture* reset_scroll_motion(const std::string& path, engine::ScrollState& scroll, float offset);
    std::unordered_map<int, std::string> pressed;
    std::unordered_map<std::string, binding_write> local_writes;
    const value* get(const control& node, std::string_view key) const;
    std::optional<binding_write> write(const control& node, std::string_view key, value data);
};

}
