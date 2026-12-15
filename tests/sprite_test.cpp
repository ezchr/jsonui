#include <algorithm>
#include <cmath>
#include <iostream>
#include <jsonui/sprite.hpp>
using namespace jsonui;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << __LINE__ << ": " #x "\n";                                                           \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

int main() {
    control c;
    c.bounds = {0, 0, 100, 50};
    c.clip = c.bounds;
    c.alpha = 1;
    c.properties = value::MakeObject();
    c.property_bag = value::MakeObject();
    texture_asset t;
    t.width = t.height = 16;
    auto q = sprite_geometry(c, t);
    CHECK(q.size() == 1 && q[0].destination.x == 25 && q[0].destination.width == 50);
    c.properties.Set("keep_ratio", value(false));
    q = sprite_geometry(c, t);
    CHECK(q.size() == 1 && q[0].destination.width == 100);
    c.properties.Set("fill", value(1));
    q = sprite_geometry(c, t);
    CHECK(q.size() == 1 && q[0].source.y == 4 && q[0].source.height == 8);
    c.properties.Set("keep_ratio", value(true));
    c.properties.Set("clip_direction", value("right"));
    c.properties.Set("clip_ratio", value(.5));
    q = sprite_geometry(c, t);
    CHECK(q.size() == 1 && q[0].destination.x == 50 && q[0].destination.width == 50);
    CHECK(q[0].source.x == 8 && q[0].source.width == 8 && q[0].source.height == 16);
    c.properties.Erase("clip_ratio");
    CHECK(sprite_geometry(c, t).empty());
    c.properties.Erase("clip_direction");
    c.properties.Set("nineslice_size", value(4));
    q = sprite_geometry(c, t);
    CHECK(q.size() == 9);
    float area = 0;
    for (auto& p : q)
        area += p.destination.width * p.destination.height;
    CHECK(area == 5000);
    c.properties.Erase("nineslice_size");
    c.properties.Set("tiled", value(true));
    q = sprite_geometry(c, t);
    CHECK(q.size() == 28);
    CHECK(q[1].destination.x == 0 && q[1].destination.y == 16);
    area = 0;
    for (auto& p : q)
        area += p.destination.width * p.destination.height;
    CHECK(area == 5000);
    c.clip = {0, 0, 0, 0};
    CHECK(sprite_geometry(c, t).empty());

    value document;
    std::string error;
    CHECK(value::Parse(R"({
        "namespace":"crop",
        "page":{"type":"screen","controls":[{"panel":{
            "type":"panel","size":[80,64],"anchor_from":"top_left","anchor_to":"top_left",
            "clips_children":true,"clip_offset":[8,-3],
            "bindings":[{"binding_name":"#panel_inset","binding_name_override":"#clip_offset"}],
            "controls":[{"sprite":{
                "type":"image","texture":"textures/probe","size":[36,52],"keep_ratio":false,
                "anchor_from":"top_left","anchor_to":"top_left","offset":[10,4],
                "uv":[4,2],"uv_size":[9,13],"clip_direction":"center","clip_ratio":0.255,
                "bindings":[{"binding_name":"#sprite_clip","binding_name_override":"#clip_ratio"}]
            }}]
        }}]}
    })",
                       document, error));
    context ctx;
    auto screen = ctx.create_document(document, "crop.page");
    const auto& frame = screen.layout({120, 100});
    CHECK(frame.controls.size() == 3 && frame.draws.size() == 1);
    const auto& clip = frame.controls[2].clip;
    CHECK(clip.x == 8 && clip.y == 0 && clip.width == 64 && clip.height == 67);
    t.width = t.height = 24;
    auto image = frame.controls[2];
    image.clip = {0, 0, 120, 100};
    q = sprite_geometry(image, t);
    const auto close = [](float a, float b) {
        return std::abs(a - b) < 0.0001f;
    };
    CHECK(q.size() == 1 && close(q[0].destination.x, 14) && close(q[0].destination.y, 10));
    CHECK(close(q[0].destination.width, 28) && close(q[0].destination.height, 40));
    CHECK(close(q[0].source.x, 5) && close(q[0].source.y, 3.5f));
    CHECK(close(q[0].source.width, 7) && close(q[0].source.height, 10));
    image.properties.Set("clip_pixelperfect", value(0));
    image.properties.Set("clip_direction", value("down"));
    q = sprite_geometry(image, t);
    CHECK(q.size() == 1 && close(q[0].destination.y, 17.26f) && close(q[0].source.y, 5.315f));
    image.properties.Set("clip_direction", value("up"));
    q = sprite_geometry(image, t);
    CHECK(q.size() == 1 && close(q[0].destination.y, 4) && close(q[0].source.y, 2));
    image.properties.Set("clip_direction", value("left"));
    q = sprite_geometry(image, t);
    CHECK(q.size() == 1 && close(q[0].destination.x, 10) && close(q[0].source.x, 4));
    value invalidMargins, margins;
    CHECK(value::Parse("[2,3]", invalidMargins, error));
    CHECK(value::Parse("[2,3,4,7]", margins, error));
    image.properties.Set("clip_direction", value("right"));
    image.properties.Set("nineslice_size", invalidMargins);
    q = sprite_geometry(image, t);
    CHECK(q.size() == 1 && close(q[0].destination.x, 19.18f) && close(q[0].source.x, 6.295f));
    auto sidecarTexture = t;
    value sidecar;
    CHECK(value::Parse(R"({"base_size":[9,13],"nineslice_size":[2,3,4,7]})", sidecar, error));
    sidecarTexture.metadata = engine::ParseTextureSidecar(sidecar);
    CHECK(sprite_geometry(image, sidecarTexture).size() == 6);
    image.properties.Set("nineslice_size", margins);
    q = sprite_geometry(image, t);
    CHECK(q.size() == 6 && close(q[0].destination.x, 19.65f) && close(q[0].source.x, 6.765f));
    CHECK(close(q[2].destination.x, 42) && close(q[2].destination.width, 4));
    CHECK(close(q[2].source.x, 9) && close(q[2].source.width, 4));
    image.properties.Set("clip_direction", value("center"));
    q = sprite_geometry(image, t);
    CHECK(q.size() == 5 && close(q[0].destination.x, 15.825f) && close(q[0].destination.y, 4.3825f));
    CHECK(close(q[2].destination.x, 15.825f) && close(q[2].destination.y, 12.355f));
    image.properties.Set("clip_direction", value("right"));
    image.properties.Set("tiled", value("x"));
    q = sprite_geometry(image, t);
    CHECK(q.size() == 25 && close(q[0].destination.x, 19.65f) && close(q[1].destination.x, 22.65f));
    CHECK(close(q[0].source.x, 6) && close(q[0].source.width, 3));
    image.properties.Erase("nineslice_size");
    q = sprite_geometry(image, t);
    CHECK(q.size() == 3 && close(q[0].destination.x, 19.18f) && close(q[1].destination.x, 28.18f));
    CHECK(close(q[1].source.x, 4) && close(q[1].source.width, 9));
    CHECK(close(q[2].destination.width, 8.82f) && close(q[2].source.width, 8.82f));
    value tileScale;
    CHECK(value::Parse("[0.5, 2]", tileScale, error));
    image.properties.Set("tiled_scale", tileScale);
    q = sprite_geometry(image, t);
    CHECK(q.size() == 6 && close(q[1].destination.x, 23.68f) && close(q[1].source.width, 9));
    image.properties.Set("tiled_scale", value(2));
    CHECK(sprite_geometry(image, t).size() == 3);
    image.properties.Set("tiled", value("garbage"));
    q = sprite_geometry(image, t);
    CHECK(q.size() == 1 && close(q[0].source.x, 6.295f));
    image.properties.Set("clip_ratio", value(1));
    CHECK(sprite_geometry(image, t).empty());
    value inset;
    CHECK(value::Parse(R"(["10%",5])", inset, error));
    screen.set("#panel_inset", inset);
    const auto& boundClip = screen.layout({120, 100}).controls[2].clip;
    CHECK(boundClip.x == 0 && boundClip.y == 5 && boundClip.width == 80 && boundClip.height == 54);
    screen.set("#sprite_clip", value(true));
    CHECK(sprite_geometry(screen.layout({120, 100}).controls[2], t).empty());
    screen.set("#sprite_clip", value(false));
    q = sprite_geometry(screen.layout({120, 100}).controls[2], t);
    CHECK(q.size() == 1 && close(q[0].destination.width, 36) && close(q[0].source.width, 9));

    value uvDocument;
    CHECK(value::Parse(R"({
        "namespace":"regions",
        "page":{"type":"screen","controls":[
            {"offset@probe":{"uv":[6,5]}},
            {"zero@probe":{"uv":[6,5],"uv_size":[0,0]}},
            {"short@probe":{"uv":[-3],"uv_size":[12]}},
            {"signed@probe":{"uv":[10,7],"uv_size":[-12,9]}},
            {"column@probe":{"uv":[true,3],"uv_size":[0,7]}},
            {"fill_column@probe":{"uv":[4,3],"uv_size":[0,7],"fill":true}},
            {"fit_column@probe":{"uv":[4,3],"uv_size":[0,7],"keep_ratio":true}},
            {"clip_column@probe":{"uv":[4,3],"uv_size":[0,7],"clip_direction":"right",
                                  "clip_ratio":0.25}},
            {"clip_column_fraction@probe":{"uv":[4,3],"uv_size":[0,7],"clip_direction":"right",
                                           "clip_ratio":0.25,"clip_pixelperfect":false}},
            {"clip_signed@probe":{"uv":[10,7],"uv_size":[-12,9],"clip_direction":"right",
                                  "clip_ratio":0.2}},
            {"filtered_column@probe":{"uv":[0.75,0],"uv_size":[0,8],"bilinear":true}},
            {"filtered_point@probe":{"uv":[0.75,0.25],"uv_size":[0,2],"bilinear":true,"fill":true}},
            {"outside@probe":{"uv":[-5,25],"uv_size":[2,-3],"bilinear":true}},
            {"tiled_edge@probe":{"uv":[20,15],"uv_size":[8,6],"size":[19,10],"tiled":"x"}},
            {"sliced_edge@probe":{"uv":[20,15],"uv_size":[8,6],"size":[16,12],"nineslice_size":2}},
            {"mask":{"type":"panel","size":[40,30],"offset":[20,0],"clips_children":true,
                     "anchor_from":"top_left","anchor_to":"top_left",
                     "controls":[{"masked_edge@probe":{"offset":[-20,0],"uv":[10,7],"uv_size":[-12,9]}}]}}
        ]},
        "probe":{"type":"image","texture":"textures/probe","size":[60,30],"keep_ratio":false,
                 "anchor_from":"top_left","anchor_to":"top_left"}
    })",
                       uvDocument, error));
    auto uvScreen = ctx.create_document(uvDocument, "regions.page");
    const auto& uvFrame = uvScreen.layout({120, 100});
    t.height = 18;
    CHECK(uvFrame.controls.size() == 18);
    for (std::size_t i : {1, 2}) {
        q = sprite_geometry(uvFrame.controls[i], t);
        CHECK(q.size() == 1 && q[0].source.x == 6 && q[0].source.y == 5);
        CHECK(q[0].source.width == 18 && q[0].source.height == 13);
    }
    q = sprite_geometry(uvFrame.controls[3], t);
    CHECK(q.size() == 1 && q[0].source.x == 0 && q[0].source.y == 0);
    CHECK(close(q[0].source.width, 9) && q[0].source.height == 0);
    q = sprite_geometry(uvFrame.controls[4], t);
    CHECK(q.size() == 1 && q[0].source.x == 10 && q[0].source.y == 7);
    CHECK(close(q[0].source.width, -10) && close(q[0].source.height, 9));
    q = sprite_geometry(uvFrame.controls[5], t);
    CHECK(q.size() == 1 && q[0].source.x == 1 && q[0].source.y == 3);
    CHECK(q[0].source.width == 0 && close(q[0].source.height, 7));
    q = sprite_geometry(uvFrame.controls[6], t);
    CHECK(q.size() == 1 && q[0].source.x == 4 && close(q[0].source.y, 6.5f));
    CHECK(q[0].source.width == 0 && q[0].source.height == 0);
    CHECK(sprite_geometry(uvFrame.controls[7], t).empty());
    CHECK(sprite_geometry(uvFrame.controls[8], t).empty());
    q = sprite_geometry(uvFrame.controls[9], t);
    CHECK(q.size() == 1 && close(q[0].destination.x, 15) && close(q[0].destination.width, 45));
    CHECK(q[0].source.x == 4 && q[0].source.width == 0);
    q = sprite_geometry(uvFrame.controls[10], t);
    CHECK(q.size() == 1 && close(q[0].destination.x, 15) && close(q[0].destination.width, 45));
    CHECK(q[0].source.x == 7 && close(q[0].source.width, -7));
    q = sprite_geometry(uvFrame.controls[11], t);
    CHECK(q.size() == 1 && q[0].source.x == .75f && q[0].source.width == 0);
    CHECK(q[0].source.y == 0 && close(q[0].source.height, 8));
    q = sprite_geometry(uvFrame.controls[12], t);
    CHECK(q.size() == 1 && q[0].source.x == .75f && q[0].source.width == 0);
    CHECK(q[0].source.y == 1.25f && q[0].source.height == 0);
    q = sprite_geometry(uvFrame.controls[13], t);
    CHECK(q.size() == 1 && q[0].source.x == 0 && q[0].source.y == 18);
    CHECK(q[0].source.width == 0 && q[0].source.height == 0);
    q = sprite_geometry(uvFrame.controls[14], t);
    CHECK(q.size() == 3 && q[0].destination.width == 8 && q[2].destination.width == 3);
    CHECK(q[0].source.x == 20 && q[0].source.y == 15);
    CHECK(q[0].source.width == 4 && q[0].source.height == 3 && q[2].source.width == 3);
    q = sprite_geometry(uvFrame.controls[15], t);
    CHECK(q.size() == 9 && q[3].source.x == 22 && q[3].source.y == 17);
    CHECK(q[3].source.width == 2 && q[3].source.height == 1);
    CHECK(q[8].source.x == 24 && q[8].source.y == 18);
    CHECK(q[8].source.width == 0 && q[8].source.height == 0);
    q = sprite_geometry(uvFrame.controls[17], t);
    CHECK(q.size() == 1 && q[0].destination.x == 20 && q[0].destination.width == 40);
    CHECK(close(q[0].source.x, 20.f / 3) && close(q[0].source.width, -20.f / 3));

    value snapDocument;
    CHECK(value::Parse(R"({
        "namespace":"pixels",
        "page":{"type":"screen","controls":[
            {"panel":{"type":"panel","size":[4.5,4.5],"offset":[2.25,1],"clips_children":true,
                      "anchor_from":"top_left","anchor_to":"top_left","controls":[
                {"cropped@probe":{"offset":[-3,-1.65],"size":[8.2,4.2],"uv":[2,3],"uv_size":[17,9]}}
            ]}},
            {"fit@probe":{"offset":[0.7,8.2],"size":[10.2,5.2],"uv_size":[8,8],"keep_ratio":true}},
            {"tile@probe":{"offset":[10.2,1.3],"size":[6.1,4.1],"uv_size":[2.4,4],"tiled":"x"}},
            {"sliced@probe":{"offset":[10.2,8.3],"size":[6.1,4.1],"nineslice_size":1}}
        ]},
        "probe":{"type":"image","texture":"textures/probe","keep_ratio":false,
                 "anchor_from":"top_left","anchor_to":"top_left"}
    })",
                       snapDocument, error));
    auto snapScreen = ctx.create_document(snapDocument, "pixels.page");
    const auto& snapFrame = snapScreen.layout({120, 100});
    CHECK(snapFrame.controls.size() == 6);
    q = sprite_geometry(snapFrame.controls[2], t, 2.f);
    CHECK(q.size() == 1 && close(q[0].destination.x, 2.25f) && close(q[0].destination.y, 1));
    CHECK(close(q[0].destination.width, 4.5f) && close(q[0].destination.height, 3));
    CHECK(close(q[0].source.x, 7.5f) && close(q[0].source.y, 6));
    CHECK(close(q[0].source.width, 9) && close(q[0].source.height, 6));
    q = sprite_geometry(snapFrame.controls[2], t, 4.f);
    CHECK(q.size() == 1 && close(q[0].source.x, 2.f + 3.f * 17.f / 8.25f));
    CHECK(close(q[0].destination.height, 2.75f));
    q = sprite_geometry(snapFrame.controls[3], t, 2.f);
    CHECK(q.size() == 1 && close(q[0].destination.x, 3) && close(q[0].destination.y, 8));
    CHECK(close(q[0].destination.width, 5.5f) && close(q[0].destination.height, 5.5f));
    CHECK(close(q[0].source.width, 8) && close(q[0].source.height, 8));
    q = sprite_geometry(snapFrame.controls[4], t, 2.f);
    CHECK(q.size() == 3 && q[0].destination.x == 10 && q[1].destination.x == 12.5f);
    CHECK(q[2].destination.x == 15 && q[2].destination.width == 1.5f);
    CHECK(close(q[2].source.width, 1.3f) && close(q[2].source.height, 4));
    q = sprite_geometry(snapFrame.controls[5], t, 2.f);
    CHECK(q.size() == 9 && close(q[0].destination.x, 10.2f) && close(q[0].destination.y, 8.3f));
    CHECK(close(q[3].destination.width, 4.1f) && close(q[3].destination.height, 2.1f));

    value smallDocument;
    CHECK(value::Parse(R"({
        "namespace":"sliced_regions",
        "page":{"type":"screen","controls":[
            {"small@probe":{"offset":[20,14],"size":[5,6],"nineslice_size":[4,4,3,3]}},
            {"signed_uv@probe":{"size":[30,20],"uv":[10,7],"uv_size":[-12,9],"nineslice_size":2}},
            {"short_uv@probe":{"size":[30,20],"uv":[4,5],"uv_size":[2,12],"nineslice_size":2}},
            {"constant_center@probe":{"size":[30,20],"uv":[4,5],"uv_size":[4,4],"nineslice_size":2}},
            {"partial_base@probe":{"size":[30,20],"uv_size":[12,9],"nineslice_size":2,"base_size":[24,0]}},
            {"narrow@probe":{"offset":[20,14],"size":[5,10],"nineslice_size":[4,4,3,3]}}
        ]},
        "probe":{"type":"image","texture":"textures/probe","keep_ratio":false,
                 "anchor_from":"top_left","anchor_to":"top_left"}
    })",
                       smallDocument, error));
    auto smallScreen = ctx.create_document(smallDocument, "sliced_regions.page");
    const auto& smallFrame = smallScreen.layout({120, 100});
    CHECK(smallFrame.controls.size() == 7);
    q = sprite_geometry(smallFrame.controls[1], t);
    CHECK(q.size() == 5 && q[0].destination.x == 20 && q[0].destination.width == 4);
    CHECK(q[0].destination.y == 14 && q[0].destination.height == 4);
    CHECK(q[1].destination.x == 22 && q[1].destination.width == 2);
    CHECK(q[1].destination.y == 17 && q[1].destination.height == 1);
    CHECK(q[1].source.x == 21 && q[1].source.y == 15);
    CHECK(q[1].source.width == -17 && q[1].source.height == -11);
    CHECK(q[2].destination.x == 22 && q[2].destination.width == 3);
    CHECK(q[3].destination.y == 17 && q[3].destination.height == 3);
    CHECK(q[4].destination.x == 22 && q[4].destination.y == 17);
    CHECK(q[0].source.width == 4 && q[2].source.width == 3);
    q = sprite_geometry(smallFrame.controls[2], t);
    CHECK(q.size() == 9 && close(q[0].source.x, 10) && close(q[0].source.width, 2));
    CHECK(close(q[3].source.x, 12) && close(q[3].source.width, -12));
    CHECK(q[4].source.x == 0 && q[4].source.width == 0);
    q = sprite_geometry(smallFrame.controls[3], t);
    CHECK(q.size() == 9 && close(q[3].source.x, 6) && close(q[3].source.width, -2));
    q = sprite_geometry(smallFrame.controls[4], t);
    CHECK(q.size() == 9 && q[3].source.x == 6 && q[3].source.y == 7);
    CHECK(q[3].source.width == 0 && q[3].source.height == 0);
    CHECK(q[3].destination.width == 26 && q[3].destination.height == 16);
    q = sprite_geometry(smallFrame.controls[5], t);
    CHECK(q.size() == 9 && close(q[0].source.width, 2) && close(q[0].source.height, 2));
    q = sprite_geometry(smallFrame.controls[6], t);
    CHECK(q.size() == 6);
    CHECK(q[1].destination.x == 20 && q[1].destination.y == 18 && q[1].destination.height == 3);
    CHECK(q[4].destination.x == 22 && q[4].destination.y == 18 && q[4].destination.height == 3);
    const auto& clippedSmallFrame = smallScreen.layout({23, 100});
    q = sprite_geometry(clippedSmallFrame.controls[1], t);
    CHECK(q.size() == 5 && q[1].destination.x == 22 && q[1].destination.width == 1);
    CHECK(q[1].source.x == 21 && q[1].source.width == -8.5f && q[1].source.height == -11);

    value boundImageDocument;
    CHECK(value::Parse(R"({
        "namespace":"bound_image",
        "page":{"type":"screen","controls":[
            {"dynamic@image":{"bindings":[
                {"binding_name":"#sprite_margins","binding_name_override":"#nineslice_size"},
                {"binding_name":"#sprite_texture","binding_name_override":"#texture"}
            ]}},
            {"signed@image":{"nineslice_size":[-2,1,-1,1]}},
            {"authored@image":{"nineslice_size":2,"bindings":[
                {"binding_name":"#authored_margins","binding_name_override":"#nineslice_size"}
            ]}},
            {"metadata@image":{}}
        ]},
        "image":{"type":"image","texture":"textures/probe","size":[20,10],"offset":[5.25,4.25],
                 "keep_ratio":false,"anchor_from":"top_left","anchor_to":"top_left"}
    })",
                       boundImageDocument, error));
    auto boundImage = ctx.create_document(boundImageDocument, "bound_image.page");
    value sliceMetadata, marginsValue;
    CHECK(value::Parse(R"({"nineslice_size":3})", sliceMetadata, error));
    const auto slicedTexture = texture_asset{{}, 24, 18, engine::ParseTextureSidecar(sliceMetadata)};
    const auto geometry = [&](std::size_t controlIndex = 1) {
        return sprite_geometry(boundImage.layout({120, 100}).controls[controlIndex], slicedTexture, 2.f);
    };
    const auto texture_path = [&] {
        return boundImage.layout({120, 100}).controls[1].properties.Find("texture")->StringOr("invalid");
    };
    CHECK(texture_path() == "textures/probe");
    boundImage.set("#sprite_margins", value(0));
    q = geometry();
    CHECK(q.size() == 9 && q[0].destination.width == 3);
    CHECK(value::Parse("[1,true,3,4]", marginsValue, error));
    boundImage.set("#sprite_margins", marginsValue);
    q = geometry();
    CHECK(q.size() == 9 && q[0].destination.width == 1 && q[0].destination.height == 1);
    boundImage.set("#sprite_margins", invalidMargins);
    q = geometry();
    CHECK(q.size() == 9 && q[0].destination.width == 1);
    boundImage.set("#sprite_margins", value(0));
    q = geometry();
    CHECK(q.size() == 1 && q[0].destination.x == 5.25f && q[0].destination.height == 10);
    boundImage.set("#sprite_margins", value());
    CHECK(geometry().size() == 1);
    boundImage.set("#sprite_margins", value(true));
    q = geometry();
    CHECK(q.size() == 9 && q[0].destination.width == 1);
    q = geometry(2);
    CHECK(q.size() == 3 && q[0].destination.x == 3.25f && q[0].destination.width == 23);
    boundImage.set("#authored_margins", value(0));
    CHECK(geometry(3).size() == 1);
    CHECK(value::Parse(R"({"nineslice_size":0})", sliceMetadata, error));
    auto zeroSlicedTexture = slicedTexture;
    zeroSlicedTexture.metadata = engine::ParseTextureSidecar(sliceMetadata);
    q = sprite_geometry(boundImage.layout({120, 100}).controls[4], zeroSlicedTexture, 2.f);
    CHECK(q.size() == 1 && q[0].destination.x == 5.25f);

    boundImage.set("#sprite_texture", value("textures/replacement"));
    CHECK(texture_path() == "textures/replacement");
    boundImage.set("#sprite_texture", value(4));
    CHECK(texture_path().empty());
    boundImage.set("#sprite_texture", value());
    CHECK(texture_path().empty());
    boundImage.set("#sprite_texture", value(std::string(1023, 'a')));
    CHECK(texture_path().size() == 1023);
    boundImage.set("#sprite_texture", value(std::string(1024, 'a')));
    CHECK(texture_path().empty());

    value maskDocument;
    CHECK(value::Parse(R"({
        "namespace":"masks",
        "page":{"type":"screen","controls":[{"window@panel":{
            "size":[20,20],"offset":[10,10],"clips_children":true,"controls":[
                {"button@panel":{"type":"button","size":[6,6],"offset":[2,2],"clips_children":1,
                                 "controls":[{"art@image":{"size":[10,6]}}]}},
                {"off_center@panel":{"size":[40,2],"offset":[-10,1],"clips_children":true,"clip_offset":[0,-6],
                                      "controls":[{"hidden@image":{"size":[40,8],"allow_clipping":false}}]}},
                {"through_center@panel":{"size":[40,2],"offset":[-10,9],"clips_children":true,
                                         "controls":[{"center_art@image":{"size":[40,2]}}]}},
                {"opt_out@panel":{"size":[5,7],"offset":[4,4],"allow_clipping":0,"clips_children":true,
                                  "controls":[
                    {"escaped@image":{"size":[12,12]}},
                    {"escaped_real@image":{"size":[12,12],"allow_clipping":1.0}},
                    {"restored@image":{"size":[12,12],"allow_clipping":1}}
                ]}},
                {"rounded_touch@image":{"size":[3,3],"offset":[20.4,0]}},
                {"rounded_outside@image":{"size":[3,3],"offset":[20.6,0]}},
                {"escaped_after_edge@image":{"size":[3,3],"offset":[20.6,0],"allow_clipping":false}},
                {"collapsed@panel":{"size":[4,4],"clip_offset":[2,0],"clips_children":true,
                                    "controls":[{"collapsed_art@image":{"size":[4,4]}}]}}
            ]
        }}]},
        "panel":{"type":"panel","anchor_from":"top_left","anchor_to":"top_left"},
        "image@panel":{"type":"image","texture":"textures/probe","keep_ratio":false}
    })",
                       maskDocument, error));
    auto maskScreen = ctx.create_document(maskDocument, "masks.page");
    const auto& maskFrame = maskScreen.layout({120, 100});
    const auto named = [&](std::string_view name) -> const control* {
        const auto it =
            std::find_if(maskFrame.controls.begin(), maskFrame.controls.end(), [&](const control& c) {
                return c.path.ends_with(name);
            });
        return it == maskFrame.controls.end() ? nullptr : &*it;
    };
    const auto batched = [&](std::string_view name) {
        const auto* node = named(name);
        return std::any_of(maskFrame.draws.begin(), maskFrame.draws.end(), [&](const draw_command& d) {
            return &maskFrame.controls[d.control_index] == node;
        });
    };
    const auto* art = named("/button/art");
    CHECK(art && art->clip.x == 12 && art->clip.y == 12 && art->clip.width == 6 && art->clip.height == 6);
    CHECK(batched("/button/art") && !batched("/hidden") && batched("/center_art"));
    const auto* hidden = named("/hidden");
    const auto* escaped = named("/escaped");
    const auto* restored = named("/restored");
    CHECK(hidden && hidden->clip.width == 120);
    CHECK(escaped && escaped->clip.width == 120 && restored && restored->clip.width == 5);
    CHECK(named("/escaped_real") && named("/escaped_real")->clip.width == 120);
    CHECK(batched("/escaped") && batched("/restored") && batched("/escaped_after_edge"));
    CHECK(batched("/rounded_touch") && !batched("/rounded_outside"));
    CHECK(batched("/collapsed_art") && sprite_geometry(*named("/collapsed_art"), t).empty());

    value eventDocument;
    CHECK(value::Parse(R"({
        "namespace":"clip_events",
        "page":{"type":"screen","controls":[{"window@panel":{
            "size":[24,20],"clips_children":true,"controls":[
                {"subject@panel":{"size":[5,5],"offset":["#subject_x",0],
                                   "clip_state_change_event":"#visibility_event"}},
                {"branch@panel":{"size":[14,12],"offset":["#branch_x",0],"clips_children":true,"controls":[
                    {"inner@panel":{"size":[5,5],"offset":["#inner_x",0],
                                     "clip_state_change_event":"$event_name"}}
                ]}}
            ]
        }}]},
        "panel":{"type":"panel","anchor_from":"top_left","anchor_to":"top_left"}
    })",
                       eventDocument, error));
    auto eventScreen =
        ctx.create_document(eventDocument, "clip_events.page", {{"$event_name", value("branch_moved")}});
    eventScreen.set("#visibility_event", true);
    eventScreen.set("#subject_x", 2);
    eventScreen.set("#branch_x", 0);
    eventScreen.set("#inner_x", 30);
    eventScreen.layout({120, 100});
    auto clipEvents = eventScreen.take_clip_notifications().events;
    CHECK(clipEvents.size() == 1 && clipEvents[0].name == "branch_moved" && clipEvents[0].clipped);
    CHECK(clipEvents[0].control_path == "page/window/branch/inner");
    CHECK(eventScreen.take_clip_notifications().events.empty());
    eventScreen.set("#subject_x", 24.4);
    eventScreen.layout({120, 100});
    CHECK(eventScreen.take_clip_notifications().events.empty());
    eventScreen.set("#subject_x", 24.6);
    eventScreen.layout({120, 100});
    eventScreen.set("#subject_x", 28);
    eventScreen.set("#branch_x", 40);
    eventScreen.set("#inner_x", 2);
    eventScreen.layout({120, 100});
    clipEvents = eventScreen.take_clip_notifications().events;
    CHECK(clipEvents.size() == 1 && clipEvents[0].name == "#visibility_event" && clipEvents[0].clipped);
    CHECK(clipEvents[0].control_path == "page/window/subject");
    eventScreen.set_control_property("page/window/subject", "#visible", value(false));
    eventScreen.set("#subject_x", 2);
    eventScreen.layout({120, 100});
    CHECK(eventScreen.take_clip_notifications().events.empty());
    eventScreen.set_control_property("page/window/subject", "#visible", value(true));
    eventScreen.set("#branch_x", 0);
    eventScreen.layout({120, 100});
    clipEvents = eventScreen.take_clip_notifications().events;
    CHECK(clipEvents.size() == 2 && clipEvents[0].name == "#visibility_event" && !clipEvents[0].clipped);
    CHECK(clipEvents[1].name == "branch_moved" && !clipEvents[1].clipped);
    eventScreen.layout({120, 100});
    CHECK(eventScreen.take_clip_notifications().events.empty());
    std::cout << "Sprite geometry and clipping checks passed\n";
}
