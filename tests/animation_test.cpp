#include <jsonui/jsonui.hpp>
#include <jsonui/sprite.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace jsonui;
namespace fs = std::filesystem;

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            std::cerr << "line " << __LINE__ << ": " #condition "\n";                                        \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

namespace {
const control& find(const frame& scene, std::string_view name) {
    const auto it = std::ranges::find_if(scene.controls, [&](const auto& node) {
        return node.id == name;
    });
    if (it == scene.controls.end())
        throw std::runtime_error("missing control: " + std::string(name));
    return *it;
}

bool near(double a, double b) {
    return std::abs(a - b) < 0.0001;
}
}

int main() {
    const auto dir =
        fs::temp_directory_path() /
        ("jsonui-animation-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    struct cleanup {
        fs::path path;

        ~cleanup() {
            std::error_code error;
            fs::remove_all(path, error);
        }
    } guard{dir};

    fs::create_directories(dir);
    std::ofstream(dir / "animation.json") << R"JSON({
      "namespace":"animation",
      "single":{"type":"screen","anims":{"anim_type":"alpha","from":0,"to":1,"easing":"IN_QUAD","start_event":"begin","end_event":"finish"}},
      "named":{"type":"screen","controls":[{"box":{"type":"panel","size":[10,10],"anims":{
        "opacity":{"anim_type":"alpha","from":0,"to":1,"duration":1},
        "move":{"anim_type":"offset","from":[0,0],"to":[10,0],"duration":1}
      }}}]},
      "signal":{"type":"screen","controls":[
        {"lamp":{"type":"image","size":[8,8],"texture":"textures/probe","$night_ink":[false,0,1,0],
          "anims":{"anim_type":"color","from":"red","to":"$night_ink","duration":1}}},
        {"caption":{"type":"label","text":"Station","color":"black",
          "anims":{"anim_type":"color","from":[0.2,0.4,0.6],"to":"nil","duration":1}}},
        {"marker":{"type":"image","size":[8,8],"texture":"textures/probe","color":"black",
          "anims":{"anim_type":"color","to":"blue","duration":1}}}
      ]},
      "chain":{"type":"screen","controls":[
        {"listener":{"type":"panel","anims":{"anim_type":"alpha","from":0,"to":1,"duration":1,"play_event":"handoff","start_event":"listen"}}},
        {"sender":{"type":"panel","anims":{"anim_type":"wait","duration":0.25,"start_event":"wait_start","end_event":"handoff","next":{"anim_type":"alpha","from":0,"to":1,"duration":1,"start_event":"fade_start","end_event":"fade_end"}}}}
      ]},
      "slow":{"type":"screen","disable_anim_fast_forward":true,"property_bag":{"#wait_duration_scaler":2},"anims":{"anim_type":"wait","duration":0.25,"end_event":"wait_end","next":{"anim_type":"alpha","from":0,"to":1,"duration":1,"start_event":"tail"}}},
      "gate":{"type":"screen","alpha":0.75,"anims":{"anim_type":"alpha","from":0,"to":1,"duration":1,"play_event":"play","reset_event":"reset","resettable":true,"start_event":"started","end_event":"ended","next":{"anim_type":"alpha","from":1,"to":0,"duration":1,"play_event":"tail"}}},
      "hidden":{"type":"screen","controls":[{"child":{"type":"panel","visible":"#show","bindings":[{"binding_name":"#show"}],"anims":{"anim_type":"alpha","from":0,"to":1,"duration":1,"start_event":"visible_start"}}}]},
      "precision":{"type":"screen","anims":{"anim_type":"alpha","from":0,"to":1,"duration":0.25,"end_event":"deadline"}},
      "presented":{"type":"screen","$remove_owner|default":false,"controls":[
        {"owner":{"type":"image","texture":"textures/probe_owner","size":[16,12],"alpha":0.8,
          "visible":"#show_owner","ignored":"$remove_owner",
          "bindings":[{"binding_name":"#show_owner"}],"anims":{
          "anim_type":"alpha","duration":1,"from":0.2,"to":0.6,"wait_until_rendered_to_play":true,
          "play_event":"begin_requested","start_event":"owner_started","reset_event":"reset_presentation"
        }}},
        {"placeholder":{"type":"image","texture":"textures/probe_missing","size":[16,12],
          "allow_debug_missing_texture":false,"anims":{
          "anim_type":"alpha","duration":1,"from":0.1,"to":0.5,"wait_until_rendered_to_play":true,
          "start_event":"placeholder_started"
        }}},
        {"allowed_placeholder":{"type":"image","texture":"textures/probe_allowed_missing","size":[16,12],
          "anims":{"anim_type":"alpha","duration":1,"from":0.1,"to":0.5,
          "wait_until_rendered_to_play":true,"start_event":"allowed_placeholder_started"}}},
        {"offscreen":{"type":"image","size":[16,12],"offset":[800,0],"anims":{
          "anim_type":"alpha","from":0.1,"to":0.5,"wait_until_rendered_to_play":true,"start_event":"offscreen_started"
        }}},
        {"panel":{"type":"panel","size":[16,12],"anims":{
          "anim_type":"alpha","from":0.1,"to":0.5,"wait_until_rendered_to_play":true,"start_event":"panel_started"
        }}},
        {"sibling":{"type":"image","size":[16,12]}}
      ]},
      "row":{"type":"panel","size":[12,12],"bindings":[
        {"binding_type":"collection_details","binding_collection_name":"items","binding_collection_prefix":"row"},
        {"binding_type":"collection_details"},
        {"binding_type":"collection","binding_collection_name":"items","binding_name":"#amount","binding_condition":"none"}
      ]},
      "metadata":{"type":"screen","property_bag":{"#source":7},"controls":[
        {"unrelated":{"type":"panel","controls":[{"metadata":{"type":"panel","property_bag":{"#source":99}}}]}},
        {"nested":{"type":"panel","controls":[{"consumer":{"type":"panel","bindings":[{"binding_type":"view","source_control_name":"metadata","resolve_ancestor_scope":true,"source_property_name":"#source","target_property_name":"#read"}]}}]}},
        {"grid":{"type":"grid","grid_dimensions":[1,2],"collection_name":"items","grid_item_template":"animation.row"}}
      ]}
    })JSON";
    context ctx;
    CHECK(ctx.load_ui_directories({dir}));
    const extent viewport{320, 180};

    value flipBookDocument;
    std::string flipBookError;
    CHECK(value::Parse(R"({
        "namespace":"flip_probe",
        "page":{"type":"screen","controls":[
            {"forward@image":{"uv":"@forward_track","disable_anim_fast_forward":true}},
            {"reverse@image":{"uv":"@reverse_track","animation_reset_name":"reset_flip_owner"}},
            {"fixed@image":{"uv":"@fixed_track","animation_reset_name":"reset_flip_owner"}},
            {"vertical@image":{"uv":"@vertical_track","uv_size":[24,3]}},
            {"slow@image":{"uv":"@slow_track"}}
        ]},
        "image":{"type":"image","texture":"textures/probe","texture_file_system":"InAppPackage",
                 "size":[30,20],"uv_size":[3,12],"keep_ratio":false},
        "forward_track":{"anim_type":"flip_book","fps":4,"frame_count":4,"frame_step":2,
                         "initial_uv":[7,5],"duration":100,"looping":false,"end_event":"flip_end",
                         "next":"@forward_tail"},
        "forward_tail":{"anim_type":"alpha","from":0.25,"to":1,"duration":1},
        "reverse_track":{"anim_type":"flip_book","fps":4,"frame_count":4,"reversible":1,
                         "reset_event":"reset_flip"},
        "fixed_track":{"anim_type":"flip_book","fps":4,"frame_count":4,"reversible":1,
                       "resettable":false,"reset_event":"reset_fixed"},
        "vertical_track":{"anim_type":"flip_book","fps":4,"frame_count":3,"orientation":"vertical"},
        "slow_track":{"anim_type":"flip_book","frame_count":2}
    })",
                       flipBookDocument, flipBookError));
    auto flipBook = ctx.create_document(flipBookDocument, "flip_probe.page");
    const texture_asset sheet{{}, 96, 36};
    services flipServices;
    flipServices.textureAsset = [&](std::string_view name,
                                    std::string_view provider) -> std::optional<texture_asset> {
        if (name == "textures/probe" && provider == "InAppPackage")
            return sheet;
        return std::nullopt;
    };
    flipBook.set_services(flipServices);
    const auto source = [&](std::string_view id) {
        const auto quads = sprite_geometry(find(flipBook.layout(viewport), id), sheet);
        return quads.at(0).source;
    };
    constexpr float inset = 1.f / 256;
    CHECK(near(source("forward").x, inset) && near(source("forward").width, 24 - 2 * inset));
    CHECK(near(source("forward").y, 0) && near(source("forward").height, 12));
    CHECK(near(source("vertical").y, inset) && near(source("vertical").height, 12 - 2 * inset));
    CHECK(near(source("vertical").x, 0) && near(source("vertical").width, 24));
    flipBook.update(.8);
    CHECK(near(source("forward").x, 24 + inset) && near(source("vertical").y, 12 + inset));
    flipBook.invalidate();
    CHECK(near(source("forward").x, 24 + inset));
    flipBook.update(.01);
    CHECK(near(source("forward").x, 48 + inset));
    flipBook.update(.01);
    CHECK(near(source("forward").x, 72 + inset));
    CHECK(flipBook.take_animation_notifications().events.empty());
    flipBook.update(.25);
    CHECK(near(source("forward").x, 72 + inset) && near(source("reverse").x, 72 + inset));
    auto flipEnd = flipBook.take_animation_notifications();
    CHECK(flipEnd.events.size() == 1 && flipEnd.events.front().name == "flip_end");
    flipBook.update(.25);
    CHECK(near(source("reverse").x, 48 + inset) && near(source("slow").x, inset));
    flipBook.update(9.0);
    CHECK(near(source("slow").x, 48 + inset));

    auto batchedFlip = ctx.create_document(flipBookDocument, "flip_probe.page");
    batchedFlip.set_services(flipServices);
    const auto batchedSource = [&](std::string_view id) {
        return sprite_geometry(find(batchedFlip.layout(viewport), id), sheet).at(0).source;
    };
    CHECK(near(batchedSource("forward").x, inset));
    batchedFlip.update(.8);
    batchedFlip.update(.01);
    batchedFlip.update(.01);
    CHECK(near(batchedSource("forward").x, 72 + inset));
    CHECK(batchedFlip.take_animation_notifications().events.empty());
    batchedFlip.update(.25);
    batchedFlip.update(.25);
    batchedFlip.update(.25);
    CHECK(near(batchedSource("forward").x, 72 + inset));
    CHECK(near(batchedSource("reverse").x, 24 + inset));
    CHECK(near(find(batchedFlip.layout(viewport), "forward").alpha, .625));
    const auto batchedEnd = batchedFlip.take_animation_notifications();
    CHECK(batchedEnd.events.size() == 1 && batchedEnd.events.front().name == "flip_end");
    CHECK(near(batchedEnd.events.front().time, 1.07));

    auto uninterruptedFlip = ctx.create_document(flipBookDocument, "flip_probe.page");
    uninterruptedFlip.set_services(flipServices);
    uninterruptedFlip.layout(viewport);
    for (int tick = 0; tick < 4; ++tick)
        uninterruptedFlip.update(.25);
    input_event resetInput;
    resetInput.phase = input_phase::activate;
    resetInput.action = "reset_flip";
    uninterruptedFlip.apply_input({resetInput});
    const auto uninterruptedSource = [&](std::string_view id) {
        return sprite_geometry(find(uninterruptedFlip.layout(viewport), id), sheet).at(0).source;
    };
    CHECK(near(uninterruptedSource("forward").x, 72 + inset));
    CHECK(near(uninterruptedSource("reverse").x, 0));
    uninterruptedFlip.update(.01);
    CHECK(near(uninterruptedSource("reverse").x, 72 + inset));

    auto resetFlip = ctx.create_document(flipBookDocument, "flip_probe.page");
    resetFlip.set_services(flipServices);
    const auto resetSource = [&](std::string_view id) {
        return sprite_geometry(find(resetFlip.layout(viewport), id), sheet).at(0).source;
    };
    CHECK(near(resetSource("reverse").x, inset));
    for (int tick = 0; tick < 5; ++tick) {
        resetFlip.update(.25);
        resetFlip.layout(viewport);
    }
    resetFlip.update(.1);
    CHECK(near(resetSource("reverse").x, 48 + inset));
    resetFlip.fire("reset_flip");
    CHECK(near(resetSource("reverse").x, 0) && near(resetSource("reverse").width, 24 - 2 * inset));
    resetFlip.invalidate();
    CHECK(near(resetSource("reverse").x, 0));
    resetFlip.update(.2);
    CHECK(near(resetSource("reverse").x, 72 + inset));
    resetFlip.update(.05);
    CHECK(near(resetSource("reverse").x, 48 + inset));
    const auto fixedBeforeReset = resetSource("fixed").x;
    resetFlip.fire("reset_flip_owner");
    CHECK(near(resetSource("reverse").x, 0) && near(resetSource("fixed").x, fixedBeforeReset));
    resetFlip.fire("reset_fixed");
    CHECK(near(resetSource("fixed").x, 0));
    resetFlip.update(.02);
    CHECK(near(resetSource("reverse").x, 72 + inset) && near(resetSource("fixed").x, 72 + inset));

    value pendingDocument;
    CHECK(value::Parse(R"({
        "namespace":"pending_sheet",
        "page":{"type":"screen","controls":[
            {"horizontal@image":{"uv":"@loop"}},
            {"vertical@image":{"uv":"@vertical"}},
            {"terminal@image":{"uv":"@once"}},
            {"empty@image":{"uv":"@empty"}},
            {"cycler":{"type":"image_cycler","uv":"@loop","size":[30,20],"uv_size":[34,12],
                       "images":[{"texture_path":"textures/probe","texture_file_system":"InAppPackage"}]}},
            {"panorama":{"type":"custom","renderer":"panorama_renderer","uv":"@loop","size":[30,20],
                         "texture":"textures/probe","texture_file_system":"InAppPackage","uv_size":[34,12]}},
            {"panel":{"type":"panel","uv":"@loop","uv_size":[34,12]}}
        ]},
        "image":{"type":"image","texture":"textures/probe","texture_file_system":"InAppPackage",
                 "size":[30,20],"uv_size":[34,12],"keep_ratio":false},
        "loop":{"anim_type":"flip_book","fps":4,"frame_count":4},
        "vertical":{"anim_type":"flip_book","fps":4,"frame_count":4,"orientation":"vertical"},
        "once":{"anim_type":"flip_book","fps":4,"frame_count":2,"looping":false},
        "empty":{"anim_type":"flip_book","fps":4,"frame_count":0}
    })",
                       pendingDocument, flipBookError));
    auto pending = ctx.create_document(pendingDocument, "pending_sheet.page");
    texture_asset pendingTexture = sheet;
    bool pendingAvailable = false;
    services pendingServices;
    pendingServices.textureAsset = [&](std::string_view name,
                                       std::string_view provider) -> std::optional<texture_asset> {
        return pendingAvailable && name == "textures/probe" && provider == "InAppPackage"
                   ? std::optional(pendingTexture)
                   : std::nullopt;
    };
    pending.set_services(pendingServices);
    const auto pendingUv = [&](std::string_view id, const char* property, std::size_t axis) {
        const auto* pair = find(pending.layout(viewport), id).properties.Find(property);
        return pair && pair->IsArray() ? pair->ArrayOrEmpty().at(axis).NumberOr(-100) : -100.0;
    };
    CHECK(near(pendingUv("horizontal", "uv", 0), inset) && near(pendingUv("horizontal", "uv", 1), 0));
    CHECK(near(pendingUv("horizontal", "uv_size", 0), -2 * inset));
    CHECK(near(pendingUv("horizontal", "uv_size", 1), 12));
    CHECK(near(pendingUv("vertical", "uv", 0), 0) && near(pendingUv("vertical", "uv", 1), inset));
    CHECK(near(pendingUv("vertical", "uv_size", 0), 34));
    CHECK(near(pendingUv("vertical", "uv_size", 1), -2 * inset));
    CHECK(near(pendingUv("cycler", "uv_size", 0), -2 * inset));
    CHECK(near(pendingUv("panorama", "uv_size", 0), -2 * inset));
    CHECK(near(pendingUv("panel", "uv_size", 0), 34));
    pending.update(.25);
    pending.update(.25);
    CHECK(near(pendingUv("terminal", "uv_size", 0), -2 * inset));
    pendingTexture.height = 0;
    pendingAvailable = true;
    pending.invalidate();
    CHECK(near(pendingUv("horizontal", "uv", 0), 48 + inset));
    CHECK(near(pendingUv("horizontal", "uv_size", 0), 24 - 2 * inset));
    CHECK(near(pendingUv("cycler", "uv", 0), 48 + inset));
    CHECK(near(pendingUv("panorama", "uv", 0), 48 + inset));
    CHECK(near(pendingUv("vertical", "uv_size", 1), -2 * inset));
    pendingTexture.height = 36;
    pending.invalidate();
    CHECK(near(pendingUv("vertical", "uv", 1), 18 + inset));
    CHECK(near(pendingUv("vertical", "uv_size", 1), 9 - 2 * inset));
    CHECK(near(pendingUv("terminal", "uv", 0), inset));
    CHECK(near(pendingUv("terminal", "uv_size", 0), -2 * inset));
    CHECK(near(pendingUv("empty", "uv", 0), inset));
    CHECK(near(pendingUv("empty", "uv_size", 0), -2 * inset));

    value extentDocument, extentSidecar;
    CHECK(value::Parse(R"({
        "namespace":"scaled_sheet",
        "page":{"type":"screen","controls":[
            {"horizontal@image":{"uv":"@horizontal"}},
            {"vertical@image":{"uv":"@vertical"}},
            {"gated@image":{"uv":"@gated"}},
            {"zero@image":{"uv":"@horizontal","texture":"textures/probe_zero_base"}}
        ]},
        "image":{"type":"image","texture":"textures/probe_scaled",
                 "size":[30,20],"uv_size":[16,8],"keep_ratio":false},
        "horizontal":{"anim_type":"flip_book","fps":4,"frame_count":4},
        "vertical":{"anim_type":"flip_book","fps":4,"frame_count":4,"orientation":"vertical"},
        "gated":{"anim_type":"flip_book","fps":4,"frame_count":4,"wait_until_rendered_to_play":true}
    })",
                       extentDocument, flipBookError));
    CHECK(value::Parse(R"({"base_size":[63.5,24.5,0]})", extentSidecar, flipBookError));
    auto scaled = ctx.create_document(extentDocument, "scaled_sheet.page");
    texture_asset scaledTexture{{}, 96, 36, engine::ParseTextureSidecar(extentSidecar)};
    auto zeroBase = scaledTexture;
    zeroBase.metadata.baseW = 0;
    zeroBase.metadata.authoredUvExtent[0] = 0;
    services extentServices;
    extentServices.textureAsset = [&](std::string_view name,
                                      std::string_view) -> std::optional<texture_asset> {
        if (name == "textures/probe_scaled")
            return scaledTexture;
        if (name == "textures/probe_zero_base")
            return zeroBase;
        return std::nullopt;
    };
    scaled.set_services(extentServices);
    const auto region = [&](std::string_view name) {
        const auto& node = find(scaled.layout(viewport), name);
        const auto& asset = name == "zero" ? zeroBase : scaledTexture;
        return sprite_geometry(node, asset).at(0).source;
    };
    const auto reportExtents = [&] {
        const auto& scene = scaled.layout(viewport);
        const std::array sprites{presented_sprite{1}, presented_sprite{2}, presented_sprite{3}};
        return scaled.notify_sprites_rendered(scene.revision, sprites);
    };
    constexpr float scaleX = 96.f / 63.5f;
    constexpr float scaleY = 36.f / 24.5f;
    CHECK(near(region("horizontal").width, (24 - 2 * inset) * scaleX));
    CHECK(near(region("horizontal").height, 8 * scaleY));
    CHECK(near(region("vertical").width, 16 * scaleX));
    CHECK(near(region("vertical").height, (9 - 2 * inset) * scaleY));
    CHECK(near(region("gated").width, 16 * scaleX) && near(region("gated").height, 8 * scaleY));
    CHECK(near(region("zero").width, 24 - 2 * inset));
    CHECK(near(region("zero").height, 8 * scaleY));
    CHECK(scaled.waiting_for_sprite_presentation() && reportExtents());
    CHECK(near(region("horizontal").width, (24 - 2 * inset) * scaleX));
    CHECK(!scaled.waiting_for_sprite_presentation());
    scaled.update(.25);
    CHECK(near(region("horizontal").x, 24 + inset));
    CHECK(near(region("horizontal").width, 24 - 2 * inset) && near(region("horizontal").height, 8 * scaleY));
    CHECK(near(region("vertical").y, 9 + inset));
    CHECK(near(region("vertical").height, 9 - 2 * inset) && near(region("vertical").width, 16 * scaleX));
    CHECK(near(region("gated").width, 24 - 2 * inset) && near(region("gated").height, 8 * scaleY));
    scaledTexture.width = 120;
    scaled.invalidate();
    CHECK(near(region("horizontal").x, 30 + inset));
    CHECK(near(region("horizontal").width, (30 - 2 * inset) * (120.f / 63.5f)));
    CHECK(scaled.waiting_for_sprite_presentation() && reportExtents());
    scaled.update(.25);
    CHECK(near(region("horizontal").width, 30 - 2 * inset));

    value asepriteDocument, asepriteSidecar;
    CHECK(value::Parse(R"({
        "namespace":"aseprite_probe",
        "page":{"type":"screen","controls":[
            {"artwork":{"type":"image","size":[24,10],"texture":"textures/probe_sheet","uv":"@track","uv_size":[24,10]}},
            {"natural":{"type":"image","size":[24,10],"texture":"textures/probe_sheet","uv":"@track"}},
            {"gated":{"type":"image","size":[24,10],"texture":"textures/probe_sheet","uv":"@gated_track",
                      "uv_size":[24,10]}},
            {"cycler":{"type":"image_cycler","size":[24,10],"uv":"@track","uv_size":[24,10],
                       "images":[{"texture_path":"textures/probe_sheet"}]}}
        ]},
        "track":{"anim_type":"aseprite_flip_book","looping":false,"reversible":true,"duration":0.1,
                 "initial_uv":[22,30],"end_event":"aseprite_ended","next":"@tail","reset_event":"reset_aseprite"},
        "gated_track":{"anim_type":"aseprite_flip_book","play_event":"start_gated","reset_event":"reset_gated"},
        "tail":{"anim_type":"alpha","from":0,"to":0,"start_event":"aseprite_tail"}
    })",
                       asepriteDocument, flipBookError));
    CHECK(value::Parse(R"({"meta":{"image":"probe_sheet.png","size":{"w":64,"h":36}},"frames":[
        {"frame":{"x":2,"y":3,"w":8,"h":6},"duration":300},
        {"frame":{"x":19,"y":7},"duration":70},
        {"frame":{"x":36,"y":10,"w":10,"h":4},"duration":130}
    ]})",
                       asepriteSidecar, flipBookError));
    auto aseprite = ctx.create_document(asepriteDocument, "aseprite_probe.page");
    const texture_asset asepriteSheet{{}, 96, 36, engine::ParseTextureSidecar(asepriteSidecar)};
    bool asepriteReady = false;
    services asepriteServices;
    asepriteServices.textureAsset = [&](std::string_view name,
                                        std::string_view) -> std::optional<texture_asset> {
        return asepriteReady && name == "textures/probe_sheet" ? std::optional(asepriteSheet) : std::nullopt;
    };
    aseprite.set_services(asepriteServices);
    aseprite.layout(viewport);
    aseprite.update(1.0);
    aseprite.layout(viewport);
    asepriteReady = true;
    aseprite.invalidate();
    const auto asepriteSource = [&](std::string_view id = "artwork") {
        return sprite_geometry(find(aseprite.layout(viewport), id), asepriteSheet).at(0).source;
    };
    CHECK(near(asepriteSource().x, 2) && near(asepriteSource().y, 3));
    CHECK(near(asepriteSource().width, 36) && near(asepriteSource().height, 10));
    CHECK(near(asepriteSource("cycler").x, 2) && near(asepriteSource("cycler").width, 36));
    CHECK(find(aseprite.layout(viewport), "natural").properties.Find("uv_size") == nullptr);
    aseprite.update(0.2999);
    CHECK(near(asepriteSource().x, 2));
    aseprite.update(0.0001);
    CHECK(near(asepriteSource().x, 2));
    aseprite.update(0.00001);
    CHECK(near(asepriteSource().x, 19) && near(asepriteSource().y, 7));
    aseprite.update(0.07);
    CHECK(near(asepriteSource().x, 36));
    aseprite.update(1.13);
    CHECK(near(asepriteSource().x, 2));
    CHECK(aseprite.take_animation_notifications().events.empty());
    aseprite.update(.31);
    CHECK(near(asepriteSource().x, 19));
    aseprite.fire("reset_aseprite");
    CHECK(near(asepriteSource().x, 0) && near(asepriteSource().y, 0) && near(asepriteSource().width, 36));
    aseprite.update(.07);
    CHECK(near(asepriteSource().x, 36));
    aseprite.fire("start_gated");
    CHECK(near(asepriteSource("gated").x, 2));
    aseprite.update(.31);
    CHECK(near(asepriteSource("gated").x, 19));
    aseprite.fire("start_gated");
    CHECK(near(asepriteSource("gated").x, 19));
    aseprite.fire("reset_gated");
    CHECK(near(asepriteSource("gated").x, 0));
    aseprite.update(1.0);
    CHECK(near(asepriteSource("gated").x, 0));
    aseprite.fire("start_gated");
    CHECK(near(asepriteSource("gated").x, 19));
    auto invalidSheet = asepriteSidecar;
    invalidSheet.Find("frames")->As<value::Array>().at(1).Set("duration", value(70.0));
    CHECK(!engine::ParseTextureSidecar(invalidSheet).animation);
    auto noMetadata = asepriteSidecar;
    noMetadata.Set("meta", value{});
    CHECK(!engine::ParseTextureSidecar(noMetadata).animation);

    auto batchedAseprite = ctx.create_document(asepriteDocument, "aseprite_probe.page");
    batchedAseprite.set_services(asepriteServices);
    const auto batchedAsepriteX = [&] {
        return sprite_geometry(find(batchedAseprite.layout(viewport), "artwork"), asepriteSheet)
            .at(0)
            .source.x;
    };
    CHECK(near(batchedAsepriteX(), 2));
    batchedAseprite.update(.2999);
    batchedAseprite.update(.0001);
    CHECK(near(batchedAsepriteX(), 2));
    batchedAseprite.update(.00001);
    CHECK(near(batchedAsepriteX(), 19));

    auto single = ctx.create<"animation.single">();
    CHECK(near(single.layout(viewport).controls.front().alpha, 0));
    auto notices = single.take_animation_notifications();
    CHECK(notices.events.size() == 1 && notices.events[0].name == "begin" && notices.events[0].time == 0);
    single.update(0.5);
    CHECK(near(single.layout(viewport).controls.front().alpha, 0.25));
    single.update(0.75);
    CHECK(near(single.layout(viewport).controls.front().alpha, 1));
    notices = single.take_animation_notifications();
    CHECK(notices.events.size() == 1 && notices.events[0].name == "finish" && notices.events[0].time == 1);
    CHECK(single.take_animation_notifications().events.empty());

    auto presented = ctx.create<"animation.presented">();
    presented.set<"#show_owner">(true);
    const auto index_of = [](const frame& scene, std::string_view id) {
        return static_cast<std::size_t>(&find(scene, id) - scene.controls.data());
    };
    const auto previous_revision = presented.layout(viewport).revision;
    CHECK(presented.waiting_for_sprite_presentation());
    presented.fire("begin_requested");
    presented.update(2.0);
    const auto& submitted = presented.layout(viewport);
    CHECK(near(find(submitted, "owner").alpha, 0.8));
    CHECK(presented.take_animation_notifications().events.empty());
    const auto submitted_revision = submitted.revision;
    const auto owner = presented_sprite{index_of(submitted, "owner")};
    const auto placeholder = presented_sprite{index_of(submitted, "placeholder")};
    const auto allowedPlaceholder =
        presented_sprite{index_of(submitted, "allowed_placeholder"), presented_texture::missing_placeholder};
    const presented_sprite unrelated[] = {
        {index_of(submitted, "sibling")},
        {index_of(submitted, "offscreen")},
        {index_of(submitted, "panel")},
        {placeholder.control_index, presented_texture::missing_placeholder}};
    CHECK(!presented.notify_sprites_rendered(previous_revision, std::array{owner}));
    CHECK(!presented.notify_sprites_rendered(submitted_revision, unrelated));
    CHECK(presented.notify_sprites_rendered(submitted_revision,
                                            std::array{owner, placeholder, allowedPlaceholder}));
    CHECK(!presented.notify_sprites_rendered(submitted_revision, std::array{owner}));
    CHECK(presented.take_animation_notifications().events.empty());
    presented.update(0.5);
    const auto& running = presented.layout(viewport);
    CHECK(near(find(running, "owner").alpha, 0.4) && near(find(running, "placeholder").alpha, 0.3));
    CHECK(near(find(running, "allowed_placeholder").alpha, 0.3));
    CHECK(near(find(running, "panel").alpha, 1));
    notices = presented.take_animation_notifications();
    CHECK(notices.events.size() == 3);
    CHECK(std::ranges::all_of(notices.events, [](const auto& event) {
        return near(event.time, 2.0);
    }));
    presented.set<"#show_owner">(false);
    presented.layout(viewport);
    presented.fire("reset_presentation");
    presented.fire("begin_requested");
    presented.set<"#show_owner">(true);
    CHECK(near(find(presented.layout(viewport), "owner").alpha, 0.2));
    presented.set_variable("$remove_owner", value(true));
    CHECK(std::ranges::none_of(presented.layout(viewport).controls, [](const auto& node) {
        return node.id == "owner";
    }));
    presented.set_variable("$remove_owner", value(false));
    CHECK(near(find(presented.layout(viewport), "owner").alpha, 0.8));

    auto named = ctx.create<"animation.named">();
    const float x0 = find(named.layout(viewport), "box").bounds.x;
    named.update(0.5);
    const auto& box = find(named.layout(viewport), "box");
    CHECK(near(box.alpha, 0.5) && near(box.bounds.x - x0, 5));

    auto signal = ctx.create<"animation.signal">();
    const auto has_color = [](const frame& scene, std::string_view id,
                              const std::array<double, 4>& expected) {
        const auto* color = find(scene, id).properties.Find("color");
        return color && color->IsArray() &&
               std::ranges::equal(color->ArrayOrEmpty(), expected, [](const auto& channel, double v) {
                   return channel.IsNumber() && near(channel.NumberOr(), v);
               });
    };
    const auto& starting_signal = signal.layout(viewport);
    CHECK(has_color(starting_signal, "lamp", {1, 0, 0, 1}));
    CHECK(has_color(starting_signal, "marker", {1, 1, 1, 1}));
    signal.update(0.5);
    const auto& fading_signal = signal.layout(viewport);
    CHECK(has_color(fading_signal, "lamp", {0.5, 0, 0.5, 0.5}));
    CHECK(has_color(fading_signal, "caption", {0.1, 0.2, 0.3, 0.5}));
    CHECK(has_color(fading_signal, "marker", {0.5, 0.5, 1, 1}));
    signal.update(0.5);
    CHECK(has_color(signal.layout(viewport), "lamp", {0, 0, 1, 0}));

    auto chain = ctx.create<"animation.chain">();
    chain.layout(viewport);
    chain.take_animation_notifications();
    chain.update(0.75);
    const auto& result = chain.layout(viewport);
    CHECK(near(find(result, "sender").alpha, 0.5));
    CHECK(near(find(result, "listener").alpha, 0.5));
    notices = chain.take_animation_notifications();
    CHECK(notices.events.size() == 3 && notices.dropped == 0);
    for (const auto& notice : notices.events)
        CHECK(near(notice.time, 0.25));
    CHECK(notices.events[0].name == "handoff" && notices.events[1].name == "fade_start" &&
          notices.events[2].name == "listen");
    CHECK(notices.events[2].control_path == find(result, "listener").path);
    chain.update(0.5);
    chain.layout(viewport);
    notices = chain.take_animation_notifications();
    CHECK(notices.events.size() == 1 && near(notices.events.front().time, 1.25));

    auto slow = ctx.create<"animation.slow">();
    slow.layout(viewport);
    slow.update(0.4);
    CHECK(near(slow.layout(viewport).controls.front().alpha, 1));
    slow.update(0.35);
    CHECK(near(slow.layout(viewport).controls.front().alpha, 0));
    notices = slow.take_animation_notifications();
    CHECK(notices.events.size() == 2 && near(notices.events[0].time, 0.5) &&
          near(notices.events[1].time, 0.75));
    slow.update(0.5);
    CHECK(near(slow.layout(viewport).controls.front().alpha, 0.5));

    auto gate = ctx.create<"animation.gate">();
    auto alpha = [&]() {
        return gate.layout(viewport).controls.front().alpha;
    };
    CHECK(near(alpha(), 0.75));
    gate.fire("play");
    CHECK(near(alpha(), 0));
    gate.update(0.5);
    CHECK(near(alpha(), 0.5));
    gate.fire("reset");
    CHECK(near(alpha(), 0.75));
    gate.update(1);
    CHECK(near(alpha(), 0.75));
    gate.fire("play");
    CHECK(near(alpha(), 0));
    gate.update(1);
    CHECK(near(alpha(), 1));
    gate.fire("tail");
    gate.layout(viewport);
    gate.update(0.25);
    CHECK(near(alpha(), 0.75));
    gate.fire("play");
    CHECK(near(alpha(), 0));

    auto hidden = ctx.create<"animation.hidden">();
    hidden.set<"#show">(true);
    hidden.layout(viewport);
    CHECK(hidden.take_animation_notifications().events.size() == 1);
    hidden.update(0.25);
    CHECK(near(find(hidden.layout(viewport), "child").alpha, 0.25));
    hidden.set<"#show">(false);
    CHECK(hidden.layout(viewport).controls.size() == 1);
    hidden.update(0.5);
    hidden.set<"#show">(true);
    CHECK(near(find(hidden.layout(viewport), "child").alpha, 0.75));
    CHECK(hidden.take_animation_notifications().events.empty());

    auto precision = ctx.create<"animation.precision">();
    precision.layout(viewport);
    const double early = std::nextafter(0.25, 0.0);
    precision.update(early);
    precision.layout(viewport);
    CHECK(precision.take_animation_notifications().events.empty());
    precision.update(0.25 - early);
    precision.layout(viewport);
    notices = precision.take_animation_notifications();
    CHECK(notices.events.size() == 1 && notices.events[0].time == 0.25);

    auto metadata = ctx.create<"animation.metadata">();
    metadata.set_collection("items", {{{"#amount", value(3)}}, {{"#amount", value(5)}}});
    const auto& scene = metadata.layout(viewport);
    CHECK(find(scene, "consumer").property_bag.Find("#read")->NumberOr(-1) == 7);
    int rows = 0;
    for (const auto& node : scene.controls) {
        if (node.id != "row")
            continue;
        CHECK(node.property_bag.Find("#row_collection_name")->StringOr("") == "items");
        CHECK(node.property_bag.Find("#row_collection_index")->NumberOr(-1) == rows);
        CHECK(node.property_bag.Find("#amount")->NumberOr(-1) == 3 + 2 * rows);
        const auto* all = node.property_bag.Find("#collections");
        CHECK(all && all->IsArray() && all->ArrayOrEmpty().size() == 1);
        CHECK(all->ArrayOrEmpty()[0].Find("collection_index")->NumberOr(-1) == rows);
        ++rows;
    }
    CHECK(rows == 2);

    value offsetDoc;
    std::string offsetError;
    CHECK(value::Parse(R"({
        "namespace":"offset_motion",
        "page":{"type":"screen","controls":[
            {"relative@peg":{"anims":{"anim_type":"offset","to":["50% + 2px","25%y"],"duration":2}}},
            {"missing_to@peg":{"anims":{"anim_type":"offset","from":[20,-8],"duration":2}}},
            {"short@peg":{"anims":{"anim_type":"offset","from":[true],"to":[8,12,100],"duration":2}}},
            {"invalid@peg":{"anims":{"anim_type":"offset","from":15,"to":[{},false],"duration":2}}},
            {"chain@peg":{"anims":"@first"}}
        ]},
        "first":{"anim_type":"offset","from":[0,0],"to":[15,20],"duration":1,"next":"@second"},
        "second":{"anim_type":"offset","to":[10,8],"duration":1},
        "peg":{"type":"panel","size":[20,16],"offset":[7,9],
               "anchor_from":"top_left","anchor_to":"top_left"}
    })",
                       offsetDoc, offsetError));
    auto motion = ctx.create_document(offsetDoc, "offset_motion.page");
    const auto at = [&](std::string_view name, float x, float y, extent size = {200, 80}) {
        const auto& bounds = find(motion.layout(size), name).bounds;
        return near(bounds.x, x) && near(bounds.y, y);
    };
    CHECK(at("relative", 0, 0) && at("missing_to", 20, -8));
    CHECK(at("short", 1, 0) && at("invalid", 0, 0));
    motion.update(1);
    CHECK(at("relative", 51, 2) && at("missing_to", 10, -4));
    CHECK(at("relative", 81, 2, {320, 100}) && at("short", 4.5, 6));
    CHECK(at("chain", 0, 0));
    motion.update(0.5);
    CHECK(at("chain", 5, 4));
    motion.update(0.5);
    CHECK(at("missing_to", 0, 0) && at("relative", 102, 4) && at("chain", 10, 8));

    value easeDoc;
    CHECK(value::Parse(R"({
        "namespace":"curves",
        "page":{"type":"screen","controls":[
            {"spring@probe":{"$curve":"spring"}},
            {"back@probe":{"$curve":"in_out_back"}},
            {"elastic@probe":{"$curve":"in_out_elastic"}},
            {"sine@probe":{"$curve":"out_sine"}},
            {"in_exp@probe":{"$curve":"in_expo"}},
            {"out_exp@probe":{"$curve":"out_expo"}},
            {"both_exp@probe":{"$curve":"in_out_expo"}},
            {"fallback@probe":{"$curve":"out_spring"}}
        ]},
        "probe":{"type":"panel","size":[8,8],"anchor_from":"top_left","anchor_to":"top_left",
                 "anims":{"anim_type":"offset","duration":1,"easing":"$curve","from":[0,0],"to":[1,0]}}
    })",
                       easeDoc, offsetError));
    auto curves = ctx.create_document(easeDoc, "curves.page");
    const auto weight = [&](std::string_view name, double expected) {
        return std::abs(find(curves.layout(viewport), name).bounds.x - expected) < 0.00001;
    };
    CHECK(weight("in_exp", 1. / 1024) && weight("both_exp", 1. / 2048));
    curves.update(.25);
    CHECK(weight("spring", .66329869) && weight("back", -.09968184));
    CHECK(weight("elastic", -.00781336) && weight("sine", .38268343));
    CHECK(weight("in_exp", .0055242717) && weight("out_exp", .82322330));
    CHECK(weight("both_exp", .015625) && weight("fallback", .25));
    curves.update(.5);
    CHECK(weight("spring", .98634630) && weight("back", 1.09968184) && weight("elastic", 1.00781336));
    curves.update(.25);
    CHECK(weight("out_exp", 1023. / 1024) && weight("both_exp", 2047. / 2048));
    CHECK(weight("spring", 1) && weight("back", 1) && weight("elastic", 1));

    // A row that ends itself stays away, and costs nothing, while the list that held it is kept.
    value listDoc;
    CHECK(value::Parse(R"({
        "namespace":"feed",
        "page":{"type":"screen","controls":[
            {"moving":{"type":"panel","size":[8,8],"anims":[
                {"anim_type":"offset","duration":100,"from":[0,0],"to":[100,0]}]}},
            {"list":{"type":"stack_panel","size":[50,"100%c"],"factory":{"name":"lines",
                "control_ids":{"line":"line@feed.line"}}}}]},
        "line":{"type":"panel","size":[50,10],"controls":[{"slot":{"type":"panel","size":[50,10],
            "anims":[{"anim_type":"wait","duration":0.2,"destroy_at_end":"line"}]}}]}
    })",
                       listDoc, offsetError));
    auto feed = ctx.create_document(listDoc, "feed.page");
    std::vector<factory_item> lines(3);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        lines[i].id = "line";
        lines[i].identity = "message:" + std::to_string(i);
    }
    feed.set_factory("lines", lines);
    const auto linesShown = [&] {
        return std::ranges::count(feed.layout(viewport).controls, "line", &control::id);
    };
    CHECK(linesShown() == 3);
    feed.update(.3);
    linesShown();
    feed.update(.1);
    CHECK(linesShown() == 0);
    for (int frame = 0; frame < 12; ++frame) {
        feed.update(1. / 60);
        CHECK(linesShown() == 0);
        // Only the moving panel and the page around it.
        CHECK(feed.last_evaluation().rebuilt <= 2);
    }
    std::cout << "Animation track forms, scheduled events, late frames, resets, hidden playheads, exact "
                 "deadlines and collection metadata passed\n";
}
