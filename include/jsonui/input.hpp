#pragma once

#include <jsonui/args.hpp>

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
    select,  // an edit box starts receiving text input
    deselect, // an edit box stops receiving text input (focus may remain)
    text_submit,
    text_selection,
    scroll_gesture_begin,
    scroll_gesture_move,
    scroll_gesture_end,
    scroll_gesture_cancel
};

// Text-editing commands for the selected edit box (game button.edit_* actions).
enum class edit_key {
    left,
    right,
    up,
    down,
    home,
    end,
    backspace,
    erase_forward,
    enter,
    select_all,
    escape,
    submit
};
enum class focus_direction { left, right, up, down, next, previous };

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
    int command = -1;    // edit_key for text events carrying an editing command
    bool extend = false; // extend the selection while moving the caret
    bool replace_text = false;
    bool place_caret = false;
};

class input_router {
  public:
    std::vector<input_event> press(const frame& scene, int pointer, float x, float y);
    std::vector<input_event> move(const frame& scene, int pointer, float x, float y);
    std::vector<input_event> leave();
    std::vector<input_event> release(const frame& scene, int pointer, float x, float y);
    std::vector<input_event> cancel(int pointer);
    std::vector<input_event> navigate(const frame& scene, focus_direction direction);
    std::vector<input_event> analog(const frame& scene, float x, float y);
    std::vector<input_event> activate(const frame& scene);
    std::vector<input_event> text(const frame& scene, std::string_view text);
    std::vector<input_event> replace_text(const frame& scene, std::string_view text);
    std::vector<input_event> backspace(const frame& scene);
    // Editing keys for the selected edit box; returns nothing when no edit box is selected.
    std::vector<input_event> key(const frame& scene, edit_key command, bool extend = false);
    // Selects (true) or deselects (false) the focused edit box for typing.
    std::vector<input_event> select_edit(const frame& scene, bool selected);
    bool page_scroll_tracks = true;
    // Wheel deltas are in notches, positive towards the start. scroll() accepts logical units.
    std::vector<input_event> wheel(const frame& scene, float x, float y, float notches);
    std::vector<input_event> scroll(const frame& scene, float x, float y, float amount);
    std::vector<input_event> scroll(const frame& scene, float x, float y, float horizontal, float vertical);
    // A controller/keyboard button (e.g. "button.menu_exit") going down or up: routes it through the
    // global and focused button_mappings of the screen, honouring scope, handle_select,
    // handle_deselect and consume_event.
    std::vector<input_event> button(const frame& scene, std::string_view id, bool down = true);
    std::vector<input_event> reconcile(const frame& scene);

    std::string_view focused() const noexcept {
        return focus_;
    }

    // Path of the edit box receiving text, or empty.
    std::string_view editing() const noexcept {
        return editing_;
    }

  private:
    std::string focus_;
    std::string editing_;
    std::vector<input_event> hover_;
    std::unordered_map<std::string, std::string> remembered_;

    enum class capture_kind { button, slider, scrollbar, pan };

    struct scroll_capture {
        std::string path;
        bool direct_thumb;
        float distance = 0;
    };

    struct capture {
        input_event event;
        float offset = 0;
        double last_value = 0, scroll_origin = 0;
        bool track_press = false;
        float start_x = 0, start_y = 0;
        float gesture_x = 0, gesture_y = 0;
        bool swiped = false;
        std::vector<scroll_capture> gestures;
        capture_kind kind = capture_kind::button;
    };

    std::unordered_map<int, capture> captures_;
    std::vector<input_event> focus(const frame& scene, const control* target);
    void begin_gestures(const frame& scene, capture& held, const control* hit, int pointer, float x, float y,
                        std::vector<input_event>& out);
    static void move_gestures(const frame& scene, capture& held, float x, float y, std::vector<input_event>& out);
    static void end_gestures(const capture& held, input_phase phase, std::vector<input_event>& out);
    std::vector<input_event> drag(const frame& scene, capture& held, float x, float y);
};
}
