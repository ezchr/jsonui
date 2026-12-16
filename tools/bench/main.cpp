// jsonui-bench: measures the per-frame cost of compiling, laying out and rasterizing screens.
//
//   jsonui-bench --pack DIR [--assets DIR] [--frames N] [--size W H] [--scale N] screen...
//
// For every screen it reports the median milliseconds of:
//   create   compiling the screen from the loaded definitions
//   first    the first layout (bindings, measurement, placement)
//   steady   a layout with nothing changed
//   dirty    a layout after a global binding changed (what a HUD does every tick)
//   anim     an update(1/60) plus layout, i.e. one animated frame
//   settled  update(1/60) plus layout once the screen's animations have run (an idle open screen)
//   raster   a CPU raster of the frame
// and the controls rebuilt per frame in the dirty and settled phases (the rest are reused).
//
// --ui DIR (repeatable, highest priority first) loads ui/ directories instead of --pack, e.g. a
// server pack's ui/ and then vanilla's. --bindings/--collections FILE give named bindings and
// collections deterministic values; --form TITLE N feeds a long server form with N buttons.
#include <jsonui/jsonui.hpp>

#include "../common/scenario.hpp"

#if defined(__linux__)
#include <dlfcn.h>
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <new>
#include <optional>
#include <string>
#include <vector>

// Counts heap allocations so the report can show allocations per frame.
namespace {
std::atomic<std::uint64_t> g_allocations{0};
}

void* operator new(std::size_t size) {
    g_allocations.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}

void operator delete(void* p) noexcept {
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}

namespace {

using clock_type = std::chrono::steady_clock;

// With ALLOCPROF set and an allocation profiler preloaded, records allocation sites of one dirty layout.
void profile_allocations(bool on) {
#if defined(__linux__)
    static auto* toggle = std::getenv("ALLOCPROF")
                              ? reinterpret_cast<void (*)(int)>(dlsym(RTLD_DEFAULT, "allocprof_set"))
                              : nullptr;
    if (toggle)
        toggle(on ? 1 : 0);
#else
    (void)on;
#endif
}

// A digest of everything a frame shows, to compare evaluation strategies frame by frame.
std::uint64_t digest(const jsonui::frame& f) {
    std::uint64_t h = 1469598103934665603ull;
    const auto mix = [&](std::string_view bytes) {
        for (unsigned char c : bytes)
            h = (h ^ c) * 1099511628211ull;
        h = (h ^ 0xff) * 1099511628211ull;
    };
    const auto number = [&](double v) {
        char buffer[32];
        std::snprintf(buffer, sizeof buffer, "%.4f", v);
        mix(buffer);
    };
    for (const auto& c : f.controls) {
        mix(c.path);
        mix(c.type);
        mix(c.text);
        for (const auto& line : c.lines)
            mix(line);
        for (double v :
             {double(c.bounds.x), double(c.bounds.y), double(c.bounds.width), double(c.bounds.height),
              double(c.clip.x), double(c.clip.y), double(c.clip.width), double(c.clip.height),
              double(c.alpha), double(c.layer), double(c.enabled), double(c.scroll_offset),
              double(c.scroll_range), double(c.slider_start), double(c.slider_end)})
            number(v);
        mix(c.properties.Dump());
        mix(c.property_bag.Dump());
    }
    for (const auto& d : f.draws) {
        number(static_cast<double>(d.kind));
        number(static_cast<double>(d.control_index));
    }
    return h;
}

double median(std::vector<double> samples) {
    if (samples.empty())
        return 0;
    std::ranges::sort(samples);
    return samples[samples.size() / 2];
}

double time_ms(const std::function<void()>& work) {
    const auto start = clock_type::now();
    work();
    return std::chrono::duration<double, std::milli>(clock_type::now() - start).count();
}

std::vector<double> repeat(int frames, const std::function<void(int)>& work) {
    std::vector<double> samples;
    samples.reserve(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i)
        samples.push_back(time_ms([&] {
            work(i);
        }));
    return samples;
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::filesystem::path> packs, extra, uiDirs;
    jsonui_tools::scenario data;
    std::vector<std::string> screens;
    int frames = 120;
    float width = 427, height = 240, scale = 2;
    bool raster = true, hashes = false;
    std::vector<std::string> vary; // bindings changed on every "dirty" frame (--vary FILE)
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--pack" && i + 1 < argc)
            packs.emplace_back(argv[++i]);
        else if (arg == "--ui" && i + 1 < argc)
            uiDirs.emplace_back(argv[++i]);
        else if (arg == "--bindings" && i + 1 < argc)
            data.bindings = jsonui_tools::read_lines(argv[++i]);
        else if (arg == "--collections" && i + 1 < argc)
            data.collections = jsonui_tools::read_lines(argv[++i]);
        else if (arg == "--form" && i + 2 < argc) {
            data.form_title = argv[++i];
            data.form_buttons = std::atoi(argv[++i]);
        } else if (arg == "--assets" && i + 1 < argc)
            extra.emplace_back(argv[++i]);
        else if (arg == "--frames" && i + 1 < argc)
            frames = std::max(1, std::atoi(argv[++i]));
        else if (arg == "--size" && i + 2 < argc) {
            width = std::strtof(argv[++i], nullptr);
            height = std::strtof(argv[++i], nullptr);
        } else if (arg == "--scale" && i + 1 < argc)
            scale = std::strtof(argv[++i], nullptr);
        else if (arg == "--no-raster")
            raster = false;
        else if (arg == "--hash")
            hashes = true;
        else if (arg == "--vary" && i + 1 < argc) {
            std::ifstream in(argv[++i]);
            for (std::string line; std::getline(in, line);)
                if (!line.empty())
                    vary.push_back(line);
        } else if (arg == "--list" && i + 1 < argc) {
            std::ifstream in(argv[++i]);
            for (std::string line; std::getline(in, line);)
                if (!line.empty())
                    screens.push_back(line);
        } else
            screens.emplace_back(arg);
    }
    if ((packs.empty() && uiDirs.empty()) || screens.empty()) {
        std::fputs("usage: jsonui-bench --pack DIR [--assets DIR] [--frames N] [--size W H] [--scale N]\n"
                   "                    [--no-raster] [--list FILE] screen...\n",
                   stderr);
        return 2;
    }

    jsonui::context ctx;
    double load = time_ms([&] {
        if (!uiDirs.empty())
            ctx.load_ui_directories(uiDirs);
        else
            ctx.load_packs(packs);
    });
    auto roots = extra;
    roots.insert(roots.end(), packs.begin(), packs.end());
    ctx.set_asset_roots(roots);
    std::printf("load %.1f ms\n", load);
    std::printf("%-48s %7s %8s %8s %8s %8s %8s %8s %8s %9s %9s %9s\n", "screen", "nodes", "create", "first",
                "steady", "dirty", "anim", "settled", "raster", "allocs", "rb/dirty", "rb/settl");

    jsonui::renderer painter(ctx.resources(), ctx.fonts());
    jsonui::hud_state hud;
    hud.health = 15;
    hud.food = 17;
    hud.armor = 9;
    jsonui::render_options options;
    options.gui_scale = scale;
    options.hud = &hud;
    const jsonui::extent viewport{width, height};

    double totals[7]{};
    for (const auto& name : screens) {
        std::optional<jsonui::screen> screen;
        double create = 0;
        try {
            create = time_ms([&] {
                screen.emplace(ctx.create(name));
            });
        } catch (const std::exception& e) {
            std::printf("%-48s skipped: %s\n", name.c_str(), e.what());
            continue;
        }
        screen->set_gui_scale(scale);
        data.apply(*screen, 0);
        screen->fire("screen.entrance");
        const jsonui::frame* frame = nullptr;
        const double first = time_ms([&] {
            frame = &screen->layout(viewport);
        });
        const auto steady = median(repeat(frames, [&](int) {
            frame = &screen->layout(viewport);
        }));
        std::uint64_t trail = digest(*frame);
        double rebuiltDirty = 0, rebuiltSettled = 0;
        const auto rebuilt = [&]() -> double {
#ifdef JSONUI_HAS_EVALUATION_STATS
            return static_cast<double>(screen->last_evaluation().rebuilt);
#else
            return 0;
#endif
        };
        const auto dirty = median(repeat(frames, [&](int i) {
            screen->set("#bench_tick", jsonui::value(static_cast<long long>(i)));
            // Deterministically flip a few real bindings: booleans, numbers and text in turn.
            for (std::size_t k = 0; k < std::min<std::size_t>(vary.size(), 6); ++k) {
                const auto& binding = vary[(static_cast<std::size_t>(i) * 6 + k) % vary.size()];
                switch ((i + static_cast<int>(k)) % 3) {
                case 0:
                    screen->set(binding, jsonui::value(i % 2 == 0));
                    break;
                case 1:
                    screen->set(binding, jsonui::value(static_cast<long long>(i % 5)));
                    break;
                default:
                    screen->set(binding, jsonui::value("text " + std::to_string(i % 4)));
                    break;
                }
            }
            frame = &screen->layout(viewport);
            rebuiltDirty += rebuilt();
            if (hashes)
                trail = trail * 31 + digest(*frame);
        }));
        rebuiltDirty /= frames;
        const auto before = g_allocations.load();
        screen->set("#bench_tick", jsonui::value(-1LL));
        profile_allocations(true);
        screen->layout(viewport);
        profile_allocations(false);
        const auto allocations = g_allocations.load() - before;
        const auto anim = median(repeat(frames, [&](int) {
            screen->update(1.f / 60.f);
            frame = &screen->layout(viewport);
            if (hashes)
                trail = trail * 31 + digest(*frame);
        }));
        // Let every finite animation finish (entrance fades, hover fades), then measure idle frames.
        for (int i = 0; i < 300; ++i) {
            screen->update(1.f / 60.f);
            screen->layout(viewport);
        }
        const auto settled = median(repeat(frames, [&](int) {
            screen->update(1.f / 60.f);
            frame = &screen->layout(viewport);
            rebuiltSettled += rebuilt();
        }));
        rebuiltSettled /= frames;
        if (hashes) {
            // Resizing changes every measurement input; then back to the original size.
            for (const jsonui::extent size : {jsonui::extent{width + 73, height + 41}, viewport}) {
                screen->set("#bench_tick", jsonui::value(-2LL));
                trail = trail * 31 + digest(screen->layout(size));
            }
            std::printf("hash %s %016llx\n", name.c_str(), static_cast<unsigned long long>(trail));
        }
        double paint = 0;
        if (raster) {
            jsonui::image target;
            target.width = static_cast<int>(width * scale);
            target.height = static_cast<int>(height * scale);
            target.rgba.assign(
                static_cast<std::size_t>(target.width) * static_cast<std::size_t>(target.height) * 4, 0);
            paint = median(repeat(std::max(1, frames / 4), [&](int i) {
                options.time = i / 60.0;
                painter.render_into(target, *frame, options);
            }));
        }
        const double row[7]{create, first, steady, dirty, anim, settled, paint};
        for (int k = 0; k < 7; ++k)
            totals[k] += row[k];
        std::printf("%-48s %7zu %8.3f %8.3f %8.3f %8.3f %8.3f %8.3f %8.3f %9llu %9.1f %9.1f\n", name.c_str(),
                    frame->controls.size(), create, first, steady, dirty, anim, settled, paint,
                    static_cast<unsigned long long>(allocations), rebuiltDirty, rebuiltSettled);
    }
    std::printf("%-48s %7s %8.3f %8.3f %8.3f %8.3f %8.3f %8.3f %8.3f\n", "TOTAL", "", totals[0], totals[1],
                totals[2], totals[3], totals[4], totals[5], totals[6]);
#if defined(__linux__)
    if (const char* out = std::getenv("ALLOCPROF"))
        if (auto* dump = reinterpret_cast<void (*)(const char*)>(dlsym(RTLD_DEFAULT, "allocprof_dump")))
            dump(out);
#endif
    return 0;
}
