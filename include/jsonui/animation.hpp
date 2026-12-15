#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace jsonui {

struct animation_event {
    std::string name;
    std::string control_path;
    std::string collection;
    int index = -1;
    double time = 0;
};

// A UI sound request (button/toggle clicks use sound_name, default "random.click").
struct sound_event {
    std::string name;
    float volume = 1, pitch = 1;
    std::string control_path;
};

struct animation_notifications {
    std::vector<animation_event> events;
    std::size_t dropped = 0;
};
}
