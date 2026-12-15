# jsonui

A standalone C++23 renderer for Minecraft Bedrock's JSON UI, with a WebAssembly editor.

## Build

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Dependencies (stb, font8x8, QR Code generator) are fetched by CMake. The fallback fonts the game
uses when a pack has none, GNU Unifont and Noto Sans, are downloaded into `build/fonts` at
configure time; pass `-DJSONUI_DOWNLOAD_FONTS=OFF` to skip them.

## Render a screen

```sh
build/jsonui-render --pack /path/to/resource_pack --size 427 240 --scale 2 --time 1 \
    pause.pause_screen pause.png
```

`--pack` must contain `ui/`. Add `--assets /path/to/data/resource_packs/vanilla` for the game's
textures and fonts. Run `jsonui-render --help` for all options.

HUD and menu custom renderers (hearts, armor, hunger, bubbles, crosshair, progress bars, splash
text, QR codes, GIFs...) draw from `render_options::hud`; renderers that show game-rendered content
(items, models, profile pictures) ask `render_options::host_images` for pixels.

## Benchmark

```sh
build/jsonui-bench --pack /path/to/resource_pack --frames 120 hud.hud_screen pause.pause_screen
```

Reports, per screen, the median milliseconds to compile, lay out (first, unchanged, after a binding
change, animated) and rasterize a frame, plus heap allocations per layout.

## Editor

Configure with `-DJSONUI_BUILD_WEB_PREVIEW=ON` under Emscripten to build `site/`.

## Licences

jsonui is MIT. Fetched dependencies keep their own licences: stb (MIT/public domain), font8x8
(public domain), QR Code generator (MIT), GNU Unifont and Noto Sans (SIL OFL 1.1, licence texts
downloaded next to the fonts).
