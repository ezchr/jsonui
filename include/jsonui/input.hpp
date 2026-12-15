#pragma once

#include <jsonui/args.hpp>

#include <chrono>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace jsonui {
struct frame;
struct control;

enum class input_phase {
    press,
    release,
    activate,
    cancel,
    focus,
    blur,
    text,
    scroll,
    change,
    hover_enter,
    hover_leave,
    text_submit,
    text_selection,
    scroll_gesture_begin,
    scroll_gesture_move,
    scroll_gesture_end
};
enum class focus_direction { left, right, up, down, next, previous };
enum class input_device { keyboard_mouse, gamepad, gamepad_and_mouse };

struct input_event {
    input_phase phase;
    std::string path;
    std::string action;
    std::string collection;
    int index = -1;
    int pointer = 0;
    float x = 0;
    float y = 0;
    float wheel = 0;
    std::string text;
    std::string property;
    value data;
    bool erase = false;
    // Button mapping metadata. An interaction marks the transition that changes selection.
    std::string source_button;
    bool handle_select = false;
    bool handle_deselect = false;
    bool interacted = false;
    bool replace_text = false;
};

class input_router {
  public:
    std::vector<input_event> press(const frame& scene, int pointer, float x, float y);
    // Sample a press at the host's monotonic event time, including replayed input.
    std::vector<input_event> press(const frame& scene, int pointer, float x, float y,
                                   std::chrono::steady_clock::time_point time);
    std::vector<input_event> move(const frame& scene, int pointer, float x, float y);
    std::vector<input_event> leave();
    std::vector<input_event> release(const frame& scene, int pointer, float x, float y);
    std::vector<input_event> cancel(int pointer);
    std::vector<input_event> navigate(const frame& scene, focus_direction direction);
    // Sample the analog cursor in GUI coordinates for the focused wheel.
    std::vector<input_event> analog(const frame& scene, float x, float y);
    // Sample normalized stick axes. Directional toggles listen to source zero.
    std::vector<input_event> stick(const frame& scene, float horizontal, float vertical, unsigned source = 0);
    std::vector<input_event> activate(const frame& scene);
    std::vector<input_event> activate(const frame& scene, input_device device);
    std::vector<input_event> enter(const frame& scene);
    // A leading CR or LF submits a single-line field. The event carries its name and current text.
    std::vector<input_event> text(const frame& scene, std::string_view text);
    // Commit the full field value returned by a platform keyboard.
    std::vector<input_event> replace_text(const frame& scene, std::string_view text);
    std::vector<input_event> backspace(const frame& scene);
    std::vector<input_event> scroll(const frame& scene, float x, float y, float amount);
    std::vector<input_event> scroll(const frame& scene, float x, float y, float horizontal, float vertical);
    // Sample a native wheel input before converting it to scroll displacement.
    std::vector<input_event> wheel(const frame& scene, float x, float y, float horizontal, float vertical);
    std::vector<input_event> reconcile(const frame& scene);

    std::string_view focused() const noexcept {
        return focus_;
    }

  private:
    struct hover_target {
        input_event leave;
        std::vector<std::string> actions;
    };

    std::string focus_;
    std::vector<hover_target> hover_;
    std::unordered_map<std::string, std::string> remembered_;

    struct scroll_capture {
        std::string path;
        bool direct_thumb;
        float distance = 0;
    };

    struct capture {
        input_event event;
        float offset = 0;
        double last_value = 0;
        bool slider = false;
        bool scrollbar = false;
        bool release_outside = false;
        bool swiped = false;
        float gesture_x = 0;
        float gesture_y = 0;
        std::vector<scroll_capture> gestures;
    };

    struct pointer_press {
        std::chrono::steady_clock::time_point time;
        float x;
        float y;
    };

    std::unordered_map<int, capture> captures_;
    std::unordered_map<std::string, pointer_press> previous_presses_;
    const control* scroll_target(const frame& scene, float x, float y) const;
    std::vector<input_event> focus(const frame& scene, const control* target);
    std::vector<input_event> drag(const frame& scene, capture& held, float x, float y);
    static void end_gestures(std::vector<input_event>& events, capture& held);
};
}
