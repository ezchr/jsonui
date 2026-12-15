# jsonui

An embeddable C++ library for Minecraft Bedrock JSON UI. Load resource packs, instantiate control templates, evaluate bindings and animations, and render a graphics-API-independent UI scene.

## Build

Requires CMake 3.28+ (3.31+ for the standalone Glaze build), a C++23 compiler, and [Glaze](https://github.com/stephenberry/glaze). CMake fetches Glaze automatically, or accepts a local checkout through `JSONUI_GLAZE_SOURCE_DIR`.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
```

```cmake
add_subdirectory(jsonui)
target_link_libraries(MyApplication PRIVATE jsonui::jsonui)
```

## Usage

```cpp
#include <jsonui/jsonui.hpp>

int main() {
    jsonui::context ui;
    if (!ui.load_pack("resource_pack"))
        return 1;

    auto screen = ui.create<"hud.hud_screen">();
    screen.set(
        jsonui::arg<"#player_name">("Steve"),
        jsonui::arg<"#health">(20)
    );

    const auto& frame = screen.layout({320, 180});
}
```

Supply the bindings and custom renderers expected by the selected resource pack. The example binding names are illustrative. Pack stacks are ordered highest priority first. Use `set_collection_rows` for persistent row identities and `take_animation_notifications` for authored animation events.

Use `screen::take_clip_notifications()` after layout to drain authored `clip_state_change_event` notifications. Each event identifies its control and reports whether the layout now places it entirely outside its clip for render batching.

Use `screen::set_ui_profile` to choose Classic or Pocket layouts and `screen::set_input_mode` to report the host's current input mode. These settings drive the pack's UI variables. Screens start in Classic with keyboard and mouse input.

Set `"focus_enabled": true` on standalone controls that should receive focus, or inherit it from a template such as vanilla's `common.button`. A pointer can still activate a button whose focus is disabled.

After submitting a frame, report its drawn, usable sprites with `screen::notify_sprites_rendered(frame.revision, sprites)`. This releases `wait_until_rendered_to_play` tracks for those controls on the next evaluation. A drawable missing-texture replacement uses `presented_texture::missing_placeholder`.

`load_pack` also reads JSON UI definitions from a locally installed Bedrock pack with `__brarchive/ui.brarchive`. For rendering, `jsonui::assets::texture` provides dimensions and sprite metadata for loose and archived textures. Use `assets::read` with the returned `resource_path` to obtain the encoded image bytes when the texture lives in an archive. See [the Bedrock 26.70.3 parity audit](docs/bedrock-26.70-parity.md) for verification and open gaps.

## Preview

```sh
./build/jsonui-inspect examples/demo demo.widgets 320 180
```

The browser preview uses Conduit and Emscripten. In repository Settings > Pages, select GitHub Actions as the publishing source, then run the web preview workflow. Pages must be enabled by a repository administrator before deployment. The editor starts with a standalone JSON UI document and automatically indexes Minecraft textures and loads basic fonts. Textures are fetched on demand. Imported textures, resource packs, and vanilla UI templates are optional. Source edits compile live without overwriting the last valid preview. Set `JSONUI_CONDUIT_REF` to pin the Conduit revision.

```sh
emcmake cmake -S . -B build-web -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DJSONUI_BUILD_WEB_PREVIEW=ON -DJSONUI_BUILD_TESTS=OFF \
  -DJSONUI_BUILD_TOOLS=OFF -DJSONUI_CONDUIT_SOURCE_DIR=/path/to/conduit
cmake --build build-web --parallel 2
python3 -m http.server 8080 --directory build-web/site
```

jsonui is an independent implementation under development. Full native parity is not yet established; game-specific controls and font metrics require host integration. No proprietary game assets are distributed.

## License

[MIT](LICENSE)
