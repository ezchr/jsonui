#include <chrono>
#include <iostream>
#include <jsonui/jsonui.hpp>

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            std::cerr
                << "Usage: jsonui-inspect PACK [namespace.control [WIDTH HEIGHT]] [--overlay PACK]...\n";
            return 2;
        }
        jsonui::context ctx;
        std::vector<std::filesystem::path> roots{argv[1]};
        std::vector<std::string> positional;
        for (int i = 2; i < argc; ++i) {
            if (std::string_view(argv[i]) == "--overlay" && i + 1 < argc)
                roots.insert(roots.begin(), argv[++i]);
            else
                positional.emplace_back(argv[i]);
        }
        auto start = std::chrono::steady_clock::now();
        bool loaded = ctx.load_packs(std::move(roots));
        for (auto& d : ctx.diagnostics())
            std::cerr << d << '\n';
        if (!loaded)
            return 1;
        auto definitions = ctx.definitions();
        std::cerr
            << definitions.size() << " definitions loaded in "
            << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()
            << " ms\n";
        if (positional.empty()) {
            for (auto& name : definitions)
                std::cout << name << '\n';
            return 0;
        }
        if (positional.size() != 1 && positional.size() != 3)
            throw std::invalid_argument("expected screen and optional width/height");
        auto screen = ctx.create(positional[0]);
        const auto& frame = screen.layout({positional.size() == 3 ? std::stof(positional[1]) : 320.f,
                                           positional.size() == 3 ? std::stof(positional[2]) : 180.f});
        auto result = jsonui::value::MakeArray();
        for (auto& c : frame.controls) {
            auto v = jsonui::value::MakeObject();
            v.Set("path", jsonui::value(c.path));
            v.Set("type", jsonui::value(c.type));
            v.Set("text", jsonui::value(c.text));
            auto bounds = jsonui::value::MakeArray();
            for (float x : {c.bounds.x, c.bounds.y, c.bounds.width, c.bounds.height})
                bounds.Push(jsonui::value(static_cast<double>(x)));
            v.Set("bounds", std::move(bounds));
            v.Set("layer", jsonui::value(c.layer));
            result.Push(std::move(v));
        }
        std::cout << result.Dump(2) << '\n';
        for (auto& n : screen.report().missingControls)
            std::cerr << "Missing control: " << n << '\n';
        for (auto& n : screen.report().invalidControls)
            std::cerr << n << '\n';
        for (auto& n : screen.report().unresolvedVariables)
            std::cerr << "Unresolved variable: " << n << '\n';
        return screen.report().missingControls.empty() && screen.report().invalidControls.empty() ? 0 : 1;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
