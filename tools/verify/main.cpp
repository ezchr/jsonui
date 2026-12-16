// jsonui-verify: renders screens over a fixed script of frames and prints an exact digest of every
// frame, so two builds (or incremental vs full evaluation, JSONUI_NO_INCREMENTAL=1) can be diffed.
//
//   jsonui-verify --pack DIR [--bindings FILE] [--collections FILE] [--list FILE] [--frames-out]
//                 [--size W H] [--scale N] screen...
//
// The script per screen: entrance, 60 animated frames (update 1/60 each), binding changes, pointer
// hover sweeps (hover-fade animations), idle frames with time advancing (settled animations), idle
// frames without time, a resize and back. Bindings named in --bindings get deterministic values
// derived from their names; collections named in --collections get three rows.
#include <jsonui/jsonui.hpp>

#include "../common/scenario.hpp"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace {

struct Digest {
    std::uint64_t h = 1469598103934665603ull;
    void bytes(const void* data, std::size_t size) {
        const auto* p = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < size; ++i)
            h = (h ^ p[i]) * 1099511628211ull;
        h = (h ^ 0xff) * 1099511628211ull;
    }
    void str(std::string_view s) { bytes(s.data(), s.size()); }
    template <class T> void pod(T v) { bytes(&v, sizeof v); }
    void r(const jsonui::rect& v) {
        pod(v.x);
        pod(v.y);
        pod(v.width);
        pod(v.height);
    }
};

std::uint64_t digest(const jsonui::frame& f) {
    Digest d;
    d.pod(f.viewport.width);
    d.pod(f.viewport.height);
    for (const auto& c : f.controls) {
        d.str(c.id);
        d.str(c.path);
        d.str(c.type);
        d.str(c.collection);
        d.pod(c.index);
        d.pod(c.layer);
        d.r(c.bounds);
        d.r(c.clip);
        d.pod(c.alpha);
        d.pod(c.enabled);
        d.str(c.text);
        for (const auto& line : c.lines)
            d.str(line);
        d.str(c.properties.Dump());
        d.str(c.property_bag.Dump());
        d.pod(c.parent_index);
        d.pod(c.scroll_offset);
        d.pod(c.scroll_range);
        d.pod(c.scroll_content);
        d.pod(c.scroll_horizontal);
        d.pod(c.scroll_viewport_length);
        d.pod(c.slider_start);
        d.pod(c.slider_end);
        d.r(c.slider_thumb);
        d.pod(c.slider_vertical);
        d.r(c.scroll_track);
        d.pod(c.scroll_max);
        for (const auto& spec : c.binding_specs)
            d.str(spec.Dump());
        d.pod(c.cycle_page);
        d.pod(c.cycle_pages);
        d.pod(c.wheel_slice);
        for (const auto& s : c.wheel_states)
            d.str(s);
        d.pod(c.slider_progress_ratio.value_or(-12345.f));
        if (c.nine_slice_override)
            for (float v : *c.nine_slice_override)
                d.pod(v);
        d.pod(c.scroll_gesture);
        d.pod(c.scroll_gesture_motion);
        d.pod(c.touch_scrollbar);
        d.str(c.text_binding);
    }
    for (const auto& dr : f.draws) {
        d.pod(static_cast<int>(dr.kind));
        d.pod(dr.control_index);
    }
    return d.h;
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::filesystem::path> packs, uiDirs;
    std::vector<std::string> screens;
    jsonui_tools::scenario data;
    float width = 427, height = 240, scale = 2;
    bool perFrame = false, stats = false;
    int dumpFrame = -1; // --dump N: print every control's path and bounds at frame N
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
        } else if (arg == "--list" && i + 1 < argc)
            for (auto& s : jsonui_tools::read_lines(argv[++i]))
                screens.push_back(std::move(s));
        else if (arg == "--size" && i + 2 < argc) {
            width = std::strtof(argv[++i], nullptr);
            height = std::strtof(argv[++i], nullptr);
        } else if (arg == "--scale" && i + 1 < argc)
            scale = std::strtof(argv[++i], nullptr);
        else if (arg == "--frames-out")
            perFrame = true;
        else if (arg == "--stats")
            stats = true;
        else if (arg == "--dump" && i + 1 < argc)
            dumpFrame = std::atoi(argv[++i]);
        else
            screens.emplace_back(arg);
    }
    if ((packs.empty() && uiDirs.empty()) || screens.empty()) {
        std::fputs("usage: jsonui-verify --pack DIR [--bindings FILE] [--collections FILE] [--list FILE] screen...\n",
                   stderr);
        return 2;
    }
    jsonui::context ctx;
    // --ui directories are listed highest priority first (a server pack's ui/ before vanilla's).
    if (!uiDirs.empty())
        ctx.load_ui_directories(uiDirs);
    else
        ctx.load_packs(packs);
    ctx.set_asset_roots(packs);
    const jsonui::extent viewport{width, height};
    double totalMs = 0;
    for (const auto& name : screens) {
        std::optional<jsonui::screen> screen;
        try {
            screen.emplace(ctx.create(name));
        } catch (const std::exception& e) {
            std::printf("%s skipped\n", name.c_str());
            continue;
        }
        const auto setData = [&](int salt) {
            data.apply(*screen, salt);
        };
        screen->set_gui_scale(scale);
        setData(0);
        screen->fire("screen.entrance");
        std::vector<std::uint64_t> digests;
        std::size_t controls = 0;
        jsonui::input_router router;
        const auto start = std::chrono::steady_clock::now();
        static const long dumpEnv = std::getenv("JSONUI_VERIFY_DUMP") ? std::atol(std::getenv("JSONUI_VERIFY_DUMP")) : -1;
        const auto frame = [&](jsonui::extent size = {}) {
            const auto& f = screen->layout(size.width > 0 ? size : viewport);
            controls = f.controls.size();
            if (static_cast<long>(digests.size()) == dumpEnv)
                for (const auto& c : f.controls)
                    std::printf("C %s vis a=%g b=%g,%g,%g,%g clip=%g,%g,%g,%g L=%d t=%s p=%s bag=%s\n", c.path.c_str(),
                                c.alpha, c.bounds.x, c.bounds.y, c.bounds.width, c.bounds.height, c.clip.x, c.clip.y,
                                c.clip.width, c.clip.height, c.layer, c.text.c_str(), c.properties.Dump().c_str(),
                                c.property_bag.Dump().c_str());
            if (static_cast<int>(digests.size()) == dumpFrame) {
                for (const auto& c : f.controls) {
                    std::printf("  F %s id=%s type=%s layer=%d en=%d parent=%d specs=%zu vlen=%g max=%g tb=%s cyc=%zu/%zu\n",
                                c.path.c_str(), c.id.c_str(), c.type.c_str(), c.layer, c.enabled, c.parent_index,
                                c.binding_specs.size(), c.scroll_viewport_length, c.scroll_max, c.text_binding.c_str(),
                                c.cycle_page, c.cycle_pages);
                    for (const auto& spec : c.binding_specs)
                        std::printf("  S %s %s\n", c.path.c_str(), spec.Dump().c_str());
                }
                for (const auto& dr : f.draws)
                    std::printf("  D %d %d\n", static_cast<int>(dr.kind), dr.control_index);
                for (const auto& c : f.controls) {
                    jsonui::frame one;
                    one.controls.push_back(c);
                    std::printf("  H %s %016llx col=%s idx=%d lines=%zu sl=%g,%g,%d wheel=%zu/%d ns=%d gest=%d,%d touch=%d horiz=%d prog=%g\n",
                                c.path.c_str(), static_cast<unsigned long long>(digest(one)), c.collection.c_str(),
                                c.index, c.lines.size(), c.slider_start, c.slider_end, c.slider_vertical,
                                c.wheel_states.size(), c.wheel_slice, c.nine_slice_override.has_value(),
                                static_cast<int>(c.scroll_gesture), static_cast<int>(c.scroll_gesture_motion),
                                static_cast<int>(c.touch_scrollbar), static_cast<int>(c.scroll_horizontal),
                                c.slider_progress_ratio.value_or(-1.f));
                    for (const auto& l : c.lines)
                        std::printf("  L %s [%s]\n", c.path.c_str(), l.c_str());
                }
            }
            digests.push_back(digest(f));
            return &f;
        };
        const jsonui::frame* f = frame();
        for (int i = 0; i < 60; ++i) {
            screen->update(1.0 / 60);
            if (i == 20)
                setData(1);
            if (i == 40)
                screen->set(data.bindings.empty() ? "#x" : data.bindings[7 % data.bindings.size()],
                            jsonui::value("changed"));
            f = frame();
        }
        // Hover sweep: pointer moves across the screen, with time advancing so hover fades run.
        for (int i = 0; i < 40; ++i) {
            const float x = width * static_cast<float>(i % 10) / 10.f + 3;
            const float y = height * static_cast<float>(i / 10) / 4.f + 5;
            screen->apply_input(router.move(*f, 0, x, y));
            screen->update(1.0 / 60);
            f = frame();
        }
        screen->apply_input(router.leave());
        // Settle: time advances, nothing else changes.
        std::size_t idleRebuilt = 0, idleReused = 0;
        for (int i = 0; i < 90; ++i) {
            screen->update(1.0 / 60);
#ifdef JSONUI_HAS_EVALUATION_STATS
            if (i == 89)
                screen->collect_volatile_reasons(true);
#endif
            f = frame();
#ifdef JSONUI_HAS_EVALUATION_STATS
            if (i >= 60) {
                idleRebuilt += screen->last_evaluation().rebuilt;
                idleReused += screen->last_evaluation().reused;
            }
#endif
        }
#ifdef JSONUI_HAS_EVALUATION_STATS
        if (stats) {
            std::printf("stats %s idle(time) rebuilt/frame=%.1f reused/frame=%.1f", name.c_str(), idleRebuilt / 30.0,
                        idleReused / 30.0);
            for (const auto& [why, count] : screen->last_evaluation().volatile_reasons)
                std::printf(" [%s: %zu]", why.c_str(), count);
            std::printf("\n");
            screen->collect_volatile_reasons(false);
        }
#endif
        // Idle without time; then a binding nobody reads; then a real change and back.
        for (int i = 0; i < 5; ++i)
            f = frame();
        screen->set("#verify_tick", jsonui::value(1LL));
        f = frame();
        setData(2);
        screen->update(1.0 / 60);
        f = frame();
        setData(0);
        screen->update(1.0 / 60);
        f = frame();
        for (int i = 0; i < 30; ++i) {
            screen->update(1.0 / 60);
            f = frame();
        }
        screen->set("#verify_tick", jsonui::value(2LL));
        f = frame({width + 73, height + 41});
        screen->set("#verify_tick", jsonui::value(3LL));
        f = frame();
        totalMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        Digest all;
        for (auto h : digests)
            all.pod(h);
        std::printf("%s controls=%zu frames=%zu digest=%016llx\n", name.c_str(), controls, digests.size(),
                    static_cast<unsigned long long>(all.h));
        if (perFrame)
            for (std::size_t i = 0; i < digests.size(); ++i)
                std::printf("  %s #%zu %016llx\n", name.c_str(), i, static_cast<unsigned long long>(digests[i]));
    }
    std::fprintf(stderr, "total %.1f ms\n", totalMs);
    return 0;
}
