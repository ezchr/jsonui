// Deterministic host data for benchmarks and verification: values for named bindings and
// collections, and a server form (title + buttons) fed the way a game client feeds one.
#pragma once
#include <jsonui/jsonui.hpp>

#include <cstdint>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace jsonui_tools {
inline std::vector<std::string> read_lines(const char* path) {
    std::vector<std::string> out;
    std::ifstream in(path);
    for (std::string line; std::getline(in, line);)
        if (!line.empty())
            out.push_back(line);
    return out;
}

inline std::uint64_t name_hash(std::string_view s) {
    std::uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s)
        h = (h ^ c) * 1099511628211ull;
    return h;
}

inline bool name_has(std::string_view s, std::initializer_list<std::string_view> words) {
    for (auto w : words)
        if (s.find(w) != std::string_view::npos)
            return true;
    return false;
}

// A deterministic value for a binding name; `salt` varies it between data revisions.
inline jsonui::value guess(std::string_view name, int salt) {
    const auto h = name_hash(name) + static_cast<std::uint64_t>(salt) * 7919;
    if (name_has(name, {"visible", "enabled", "is_", "show", "has_", "toggle_state", "#state"}))
        return jsonui::value((h % 4) != 0);
    if (name_has(name, {"texture", "image", "icon", "path"}))
        return jsonui::value(std::string());
    if (name_has(name, {"progress", "ratio", "percent", "value", "amount", "count", "level", "index"}))
        return jsonui::value(static_cast<double>(h % 100) / 100.0);
    return jsonui::value("Text " + std::to_string(h % 97));
}

struct scenario {
    std::vector<std::string> bindings, collections;
    std::string form_title; // non-empty: feed a long server form with this title
    int form_buttons = 12;

    void apply(jsonui::screen& screen, int salt) const {
        for (const auto& b : bindings)
            screen.set(b, guess(b, salt));
        for (const auto& c : collections) {
            std::vector<jsonui::bindings> rows(3);
            for (int r = 0; r < 3; ++r)
                for (std::size_t k = 0; k < bindings.size(); k += 13)
                    rows[static_cast<std::size_t>(r)].insert_or_assign(bindings[k], guess(bindings[k], salt + r));
            screen.set_collection(c, std::move(rows));
        }
        if (!form_title.empty())
            apply_form(screen, salt);
    }

    void apply_form(jsonui::screen& screen, int salt) const {
        const std::string content = "Choose an option below. Revision " + std::to_string(salt);
        screen.set("#title_text", jsonui::value(form_title));
        screen.set("#form_text", jsonui::value(content));
        screen.set("#form_button_length", jsonui::value(static_cast<long long>(form_buttons)));
        screen.set("#form_button_contents", jsonui::value(static_cast<double>(form_buttons)));
        screen.set("#submit_button_visible", jsonui::value(true));
        screen.set("#close_button_visible", jsonui::value(true));
        screen.set("#is_using_gamepad", jsonui::value(false));
        jsonui::factory_item root;
        root.id = "long_form";
        root.properties.insert_or_assign("#title_text", jsonui::value(form_title));
        root.properties.insert_or_assign("#form_text", jsonui::value(content));
        screen.set_factory("server_form_factory", {root});
        std::vector<jsonui::factory_item> items;
        std::vector<jsonui::bindings> rows;
        for (int i = 0; i < form_buttons; ++i) {
            jsonui::factory_item item;
            item.id = "button";
            item.collection = "form_buttons";
            item.index = i;
            items.push_back(std::move(item));
            jsonui::bindings row;
            row.insert_or_assign("#form_button_text",
                                 jsonui::value("§lButton " + std::to_string(i) + "\n§r§7" +
                                               std::to_string(10 + i * 3) + " playing"));
            row.insert_or_assign("#form_button_texture",
                                 jsonui::value(i % 3 == 0 ? std::string() : "textures/ui/icon_" + std::to_string(i % 5)));
            row.insert_or_assign("#form_button_texture_file_system",
                                 jsonui::value(std::string(i % 3 == 0 ? "" : "InUserPackage")));
            rows.push_back(std::move(row));
        }
        screen.set_factory("buttons", std::move(items));
        screen.set_collection("form_buttons", std::move(rows));
    }
};
} // namespace jsonui_tools
