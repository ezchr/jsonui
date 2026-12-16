#pragma once

#include <filesystem>
#include <jsonui/detail/UiLayout.hpp>
#include <jsonui/frame.hpp>
#include <jsonui/input.hpp>
#include <jsonui/platform.hpp>
#include <jsonui/text.hpp>
#include <memory>
#include <span>

namespace jsonui {
using bindings = engine::Vars;
using services = engine::UiServices;
using font_kind = engine::FontKind;
using factory_item = engine::FactoryItem;
using build_report = engine::BuildReport;
using texture_sidecar = engine::TextureSidecar;

#define JSONUI_HAS_EVALUATION_STATS 1
// Incremental evaluation statistics of a screen's last layout.
struct evaluation_stats {
    std::size_t reused = 0;  // controls moved over unchanged from the previous layout
    std::size_t rebuilt = 0; // controls instantiated anew
    std::size_t passes = 0;  // evaluations in the layout (animation replays add passes)
    // Filled while collection is enabled: why controls could not be reused, by count.
    std::vector<std::pair<std::string, std::size_t>> volatile_reasons;
};

struct collection_row {
    std::string identity;
    bindings properties;
};

struct clip_state_event {
    std::string name;
    std::string control_path;
    std::string collection;
    int index = -1;
    bool clipped = false;
};

struct clip_notifications {
    std::vector<clip_state_event> events;
    std::size_t dropped = 0;
};

class screen;

class binding_writer {
  public:
    explicit binding_writer(screen& s) : target(s) {
    }

    void set(std::string_view name, value v);

    template <fixed_string Name, class T> void set(T&& v) {
        static_assert(Name.starts_with('#'));
        set(Name.view(), to_value(std::forward<T>(v)));
    }

  private:
    screen& target;
};
template <class T> struct binder;

class context {
  public:
    context();
    ~context();
    context(context&&) noexcept;
    context& operator=(context&&) noexcept;
    context(const context&) = delete;
    context& operator=(const context&) = delete;

    bool load_packs(std::vector<std::filesystem::path> roots);
    bool load_packs(std::vector<std::filesystem::path> roots, texture_mounts mounts);

    bool load_pack(const std::filesystem::path& root) {
        return load_packs({root});
    }

    bool load_ui_directories(std::vector<std::filesystem::path> roots);

    // Native variable profile (defaults to windows_desktop). Changing it re-resolves definitions on the
    // next load/reload; screens created afterwards see the new values.
    void set_platform(jsonui::platform profile);
    jsonui::platform current_platform() const;
    void set_native_variable(std::string_view name, value v);
    void set_native_variables(bindings natives);
    const bindings& native_variables() const;

    // Resources shared by every screen created from this context.
    std::shared_ptr<const jsonui::assets> resources() const;
    std::shared_ptr<const font_system> fonts() const;
    // Replace the asset roots (textures, texts, fonts) independently of the UI definition roots.
    void set_asset_roots(std::vector<std::filesystem::path> roots);
    void set_locale(std::string locale);
    bool reload();
    bool changed() const;
    const std::vector<std::string>& diagnostics() const;
    std::vector<std::string> definitions();
    value definition_document(std::string_view reference);
    screen create_document(value document, std::string_view reference, bindings variables = {});
    screen create(std::string_view reference, bindings variables = {});
    template <fixed_string Name> screen create(bindings variables = {});

  private:
    struct impl;
    std::unique_ptr<impl> p;
    bool load(std::vector<std::filesystem::path>, bool, texture_mounts = {});
};

class screen {
  public:
    ~screen();
    screen(screen&&) noexcept;
    screen& operator=(screen&&) noexcept;
    screen(const screen&) = delete;
    screen& operator=(const screen&) = delete;
    void set(std::string_view name, value v);

    template <fixed_string Name, class T> void set(T&& v) {
        static_assert(Name.starts_with('#'));
        set(Name.view(), to_value(std::forward<T>(v)));
    }

    template <class T>
        requires(!std::same_as<std::remove_cvref_t<T>, value>)
    void set(std::string_view name, T&& v) {
        set(name, to_value(std::forward<T>(v)));
    }

    template <class... A>
        requires(sizeof...(A) > 0 && (std::same_as<std::remove_cvref_t<A>, named_arg> && ...))
    void set(A&&... a) {
        (set(a.name, std::forward<A>(a).data), ...);
    }

    template <class T>
        requires requires(binding_writer& w, const T& v) { binder<T>::bind(w, v); }
    void set(const T& obj) {
        binding_writer writer(*this);
        binder<T>::bind(writer, obj);
    }

    bool unset(std::string_view name);
    void set_variable(std::string_view name, value v);
    bool unset_variable(std::string_view name);
    void set_collection(std::string_view name, std::vector<bindings> rows);
    void set_collection_rows(std::string_view name, std::vector<collection_row> rows);
    void set_factory(std::string_view name, std::vector<factory_item> items);

    void set_services(services svc);
    // Physical pixels per GUI unit; affects text alignment snapping.
    void set_gui_scale(float scale);
    bool set_input_mode(input_mode mode);
    void set_ui_profile(ui_profile profile);
    void fire(std::string_view event);

    animation_notifications take_animation_notifications();
    clip_notifications take_clip_notifications();
    bool waiting_for_sprite_presentation() const;
    bool notify_sprites_rendered(std::size_t frame_revision, std::span<const presented_sprite> sprites);
    // Sounds requested by input since the last call (host plays them).
    std::vector<sound_event> take_sounds();

    void apply_input(const std::vector<input_event>& events);
    // Returns edit selection and submission notifications in dispatch order.
    std::vector<input_event> apply_input_and_collect(const std::vector<input_event>& events);
    void set_control_property(std::string_view path, std::string_view property, value v);
    void update(double elapsed_seconds);
    void invalidate();
    const frame& layout(extent viewport);
    const build_report& report() const;
    bool animating() const;
    const evaluation_stats& last_evaluation() const noexcept;
    void collect_volatile_reasons(bool on);
    size_t evaluation_count() const;
    std::size_t compilation_count() const;

  private:
    friend class context;
    void evaluate_pending_sheet_updates();
    void apply_input_impl(const std::vector<input_event>& events, std::vector<input_event>* notifications);
    struct impl;
    explicit screen(std::unique_ptr<impl>);
    std::unique_ptr<impl> p;
};

template <fixed_string Name> screen context::create(bindings vars) {
    static_assert(Name.contains('.'), "Expected namespace.control");
    return create(Name.view(), std::move(vars));
}

}
