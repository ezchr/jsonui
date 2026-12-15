#include "archive_fixture.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <jsonui/jsonui.hpp>
#include <stdexcept>
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << "line " << __LINE__ << ": " #x "\n";                                                \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

struct player {
    std::string name;
    int health;
};

template <> struct jsonui::binder<player> {
    static void bind(jsonui::binding_writer& w, const player& p) {
        w.set<"#name">(p.name);
        w.set<"#health">(p.health);
    }
};
namespace fs = std::filesystem;

int main() {
    auto dir = fs::temp_directory_path() /
               ("jsonui-api-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    struct cleanup {
        fs::path p;

        ~cleanup() {
            std::error_code e;
            fs::remove_all(p, e);
        }
    } guard{dir};

    fs::create_directories(dir / "base/ui");
    fs::create_directories(dir / "base/extra");
    fs::create_directories(dir / "overlay/ui");
    std::ofstream(dir / "base/ui/_ui_defs.json") << R"({"ui_defs":["extra/templates.ui","ui/screen.json"]})";
    std::ofstream(dir / "base/extra/templates.ui")
        << R"({"namespace":"demo","template":{"type":"label","text":"#name","anchor_from":"top_left","anchor_to":"top_left","size":[50,10],"bindings":[{"binding_name":"#name"}]}})";
    std::ofstream(dir / "base/ui/_global_variables.json")
        << R"({"$gap":3,"$notice_style":false,"$notice_style|default":"notice.caption"})";
    std::ofstream(dir / "base/ui/screen.json")
        << R"({"namespace":"demo","screen":{"type":"screen","controls":[{"label@demo.template":{"offset":["$gap",4]}},{"button":{"type":"button","size":[20,20],"layer":2,"anchor_from":"top_left","anchor_to":"top_left"}}]},})";
    std::ofstream(dir / "base/ui/unlisted.json") << R"({"namespace":"unlisted","screen":{"type":"screen"}})";
    std::ofstream(dir / "overlay/ui/_ui_defs.json") << R"({"ui_defs":[]})";
    std::ofstream(dir / "overlay/ui/screen.json")
        << R"({"screen":{"modifications":[{"array_name":"controls","operation":"insert_back","value":[{"icon":{"type":"image","texture":"textures/ui/icon","size":[8,8]}}]}]}})";
    jsonui::context ctx;
    CHECK(ctx.load_packs({dir / "overlay", dir / "base"}));
    CHECK(ctx.diagnostics().empty());
    CHECK(!ctx.changed());
    CHECK(ctx.definitions().size() == 2);
    auto screen = ctx.create<"demo.screen">();
    screen.set(player{"Steve", 20});
    auto& first = screen.layout({320, 180});
    CHECK(first.controls.size() == 4);
    CHECK(first.draws.size() == 2);
    CHECK(first.controls[1].text == "Steve" && first.controls[1].bounds.x == 3);
    CHECK(first.hit_test(5, 5) && first.hit_test(5, 5)->id == "button");
    CHECK(screen.evaluation_count() == 1 && screen.compilation_count() == 1);
    screen.set<"#name">("Steve");
    screen.layout({320, 180});
    CHECK(screen.evaluation_count() == 1);
    screen.set(jsonui::arg<"#name">("Alex"), jsonui::arg("#health", 18));
    CHECK(screen.layout({320, 180}).controls[1].text == "Alex");
    CHECK(screen.compilation_count() == 1);
    screen.layout({640, 360});
    CHECK(screen.evaluation_count() == 3);
    screen.set_variable("$gap", jsonui::value(9));
    CHECK(screen.layout({640, 360}).controls[1].bounds.x == 9);
    CHECK(screen.compilation_count() == 2);
    std::ofstream(dir / "base/extra/templates.ui", std::ios::app) << "\n";
    CHECK(ctx.changed());
    CHECK(ctx.reload());
    CHECK(!ctx.changed());
    CHECK(screen.layout({320, 180}).controls[1].text == "Alex");

    const auto registrationBase = dir / "registration_base";
    const auto registrationMiddle = dir / "registration_middle";
    const auto registrationTop = dir / "registration_top";
    fs::create_directories(registrationBase / "ui");
    fs::create_directories(registrationBase / "extra");
    fs::create_directories(registrationMiddle / "ui");
    fs::create_directories(registrationTop / "ui");
    std::ofstream(registrationBase / "ui/_ui_defs.json")
        << R"({"ui_defs":["ui/z_patch.json","ui/anonymous.json","ui/a_screen.json"]})";
    std::ofstream(registrationBase / "ui/a_screen.json")
        << R"({"namespace":"registered","page":{"type":"screen","controls":[{"base@registered.base":{}}]}})";
    std::ofstream(registrationTop / "ui/z_patch.json")
        << R"({"namespace":"registered","page":{"modifications":[
          {"array_name":"controls","operation":"insert_back","value":[{"top@registered.top":{}}]}
        ]}, "other":{"type":"panel"}})";
    std::ofstream(registrationBase / "ui/anonymous.json")
        << R"({"anonymous":{"type":"label","text":"Original default namespace"}})";
    std::ofstream(registrationTop / "ui/anonymous.json")
        << R"({"namespace":"unexpected","anonymous":{"text":"Patched default namespace"}})";
    std::ofstream(registrationBase / "extra/base.ui")
        << R"({"namespace":"registered","base":{"type":"label","text":"From the base pack"}})";
    std::ofstream(registrationMiddle / "ui/a_screen.json")
        << R"({"namespace":"unexpected","page":{"modifications":[
          {"array_name":"controls","operation":"insert_back","value":[{"middle@registered.top":{}}]}
        ]}})";
    std::ofstream(registrationMiddle / "ui/unregistered.json")
        << R"({"namespace":"unregistered_middle","hidden":{"type":"panel"}})";
    std::ofstream(registrationTop / "ui/_ui_defs.json")
        << R"({"ui_defs":["extra/base.ui","ui/top.json","ui/a_screen.json","extra/later.ui"]})";
    std::ofstream(registrationTop / "ui/top.json")
        << R"({"namespace":"registered","top":{"type":"label","text":"From the top pack"},
              "status@registered.top":{"text":"Top template"},
              "status@registered.base":{"text":"Base template"}})";
    jsonui::context registration;
    CHECK(registration.load_packs({registrationTop, registrationMiddle, registrationBase}));
    CHECK(registration.definitions().size() == 6);
    auto registeredPage = registration.create("registered.page");
    const auto& registered = registeredPage.layout({320, 180});
    CHECK(registered.controls.size() == 3);
    CHECK(registered.controls[1].id == "base" && registered.controls[1].text == "From the base pack");
    CHECK(registered.controls[2].id == "middle" && registered.controls[2].text == "From the top pack");
    CHECK(registration.definition_document("registered.status").Find("status@registered.top"));
    CHECK(registration.create("_root.anonymous").layout({320, 180}).controls[0].text ==
          "Patched default namespace");
    CHECK(registration.diagnostics().size() == 1 &&
          registration.diagnostics().front().ends_with("missing extra/later.ui"));
    CHECK(!registration.changed());
    std::ofstream(registrationBase / "extra/later.ui")
        << R"({"namespace":"registered","later":{"type":"panel"}})";
    CHECK(registration.changed());
    CHECK(registration.reload());
    CHECK(registration.diagnostics().empty() && registration.definitions().size() == 7);
    CHECK(!registration.changed());

    const auto inheritedPack = dir / "inherited_pack";
    fs::create_directories(inheritedPack / "ui");
    std::ofstream(inheritedPack / "ui/_ui_defs.json")
        << R"({"ui_defs":["ui/c_children.json","ui/b_homonyms.json","ui/a_parents.json"]})";
    std::ofstream(inheritedPack / "ui/_global_variables.json")
        << R"({"$mouse":"selector_a","$boolean_choice|default":true})";
    std::ofstream(inheritedPack / "ui/a_parents.json") << R"({
        "namespace":"prepass",
        "label_template":{"type":"label"},
        "shared@label_template":{"alpha":0.5,"color":null,"property_bag":{"#first":1}},
        "plain_parent":{"type":"label"},
        "selector_a":{"type":"label","text":"First selector","alpha":0.5},
        "selector_b":{"type":"label","text":"Second selector"},
        "true":{"type":"label","text":"Boolean default"},
        "$literal":{"type":"label","text":"Literal declaration name"}
    })";
    std::ofstream(inheritedPack / "ui/b_homonyms.json") << R"({
        "namespace":"prepass",
        "shared@label_template":{"alpha":0.8,"color":[1,0,0],"text":"Inherited from the second declaration",
                                 "property_bag":{"#second":2}},
        "plain_parent":{"type":"label","text":"Unused plain homonym"}
    })";
    std::ofstream(inheritedPack / "ui/c_children.json") << R"({
        "namespace":"prepass",
        "static_child@shared":{"alpha":0.25,"property_bag":{"#own":3}},
        "blocked_child@shared":{"text":null},
        "plain_child@plain_parent":{},
        "loop_a@loop_b":{"type":"label","text":"Own cyclic value"},
        "loop_b@loop_a":{"size":[40,10]},
        "static_literal@$literal":{},
        "named_dynamic@$pick":{"type":"label","text":"Own declared body"},
        "named_missing@unknown_parent":{"type":"label","text":"Own body with missing parent"},
        "dynamic_page":{"type":"screen","$pick":"selector_a","$numeric|default":42,"controls":[
            {"named@named_dynamic":{}},
            {"selected@$pick":{"$pick":"selector_b","controls":[{"later@$pick":{}}]}},
            {"inner":{"type":"panel","$pick":2,"$pick|default":"selector_b","controls":[{"exact@$pick":{}}]}},
            {"external@$mouse":{}},
            {"fallback@$boolean_choice":{}},
            {"numeric@$numeric":{"type":"label","text":"Empty converted default"}}
        ]}
    })";
    jsonui::context inherited;
    CHECK(inherited.load_pack(inheritedPack));
    auto staticChild = inherited.create("prepass.static_child");
    const auto& child = staticChild.layout({160, 90});
    const auto& label = child.controls.at(0);
    CHECK(label.text == "Inherited from the second declaration" && label.alpha == 0.25f);
    const auto* color = label.properties.Find("color");
    CHECK(color && color->array.size() == 3 && color->array[0].Integer() == 1);
    const auto* own = label.property_bag.Find("#own");
    CHECK(own && own->Integer() == 3 && !label.property_bag.Find("#first") &&
          !label.property_bag.Find("#second"));
    CHECK(inherited.create("prepass.blocked_child").layout({160, 90}).controls[0].text.empty());
    CHECK(inherited.create("prepass.shared").layout({160, 90}).controls[0].text.empty());
    CHECK(inherited.create("prepass.plain_child").layout({160, 90}).controls[0].text.empty());
    auto loop = inherited.create("prepass.loop_a");
    const auto& loopLabel = loop.layout({160, 90}).controls[0];
    const auto* loopSize = loopLabel.properties.Find("size");
    CHECK(loopLabel.text == "Own cyclic value" && loopSize && loopSize->array.size() == 2 &&
          loopSize->array[0].Integer() == 40);
    auto dynamic = inherited.create("prepass.dynamic_page");
    const auto& dynamicFrame = dynamic.layout({160, 90});
    CHECK(dynamicFrame.controls.size() == 9);
    CHECK(dynamicFrame.controls[1].text == "Own declared body" && dynamicFrame.controls[1].alpha == 1.0f);
    CHECK(dynamicFrame.controls[2].text == "First selector");
    CHECK(dynamicFrame.controls[3].text == "Second selector");
    CHECK(dynamicFrame.controls[5].text == "First selector");
    CHECK(dynamicFrame.controls[6].text == "First selector");
    CHECK(dynamicFrame.controls[7].text == "Boolean default");
    CHECK(dynamicFrame.controls[8].text == "Empty converted default");
    CHECK(dynamic.report().missingControls.empty() && dynamic.report().unresolvedVariables.empty());
    auto literal = inherited.create("prepass.static_literal");
    CHECK(literal.layout({160, 90}).controls[0].text == "Literal declaration name");
    CHECK(literal.report().unresolvedVariables.empty());
    auto absentParent = inherited.create("prepass.named_missing");
    CHECK(absentParent.layout({160, 90}).controls[0].text == "Own body with missing parent");
    CHECK(absentParent.report().missingControls.empty());

    jsonui::value val;
    std::string error;
    CHECK(jsonui::value::Parse(
        R"({"namespace":"prepass","shared":{"type":"label","text":"Editor replacement"}})", val, error));
    auto editor = inherited.create_document(val, "prepass.static_child");
    CHECK(editor.layout({160, 90}).controls[0].text == "Editor replacement");
    CHECK(jsonui::value::Parse("\xef\xbb\xbf{\"z\":1, /* comment */ \"a\":\"\\u2764\",}", val, error));
    CHECK(val.object[0].first == "z" && val.object[1].first == "a");
    CHECK(!jsonui::value::Parse("{\"a\":1} garbage", val, error));
    CHECK(jsonui::value::Parse(R"([9007199254740993,4e0,4.0,4,"5e0",/*2e2*/-5E+0])", val, error));
    CHECK(val.array[0].Integer() == 9007199254740993LL && val.array[0].Dump() == "9007199254740993");
    CHECK(!val.array[1].Integer() && !val.array[2].Integer() && val.array[3].Integer() == 4);
    CHECK(val.array[4].string == "5e0" && !val.array[5].Integer() && val.array[5].number == -5);
    CHECK(jsonui::value::Parse(R"([18446744073709551615,9223372036854775808,1.0])", val, error));
    CHECK(val.array[0].UnsignedInteger() == UINT64_MAX && val.array[0].Dump() == "18446744073709551615");
    CHECK(val.array[1].UnsignedInteger() == (std::uint64_t{1} << 63) && !val.array[1].Integer());
    CHECK(!val.array[2].Integer() && !val.array[2].UnsignedInteger());
    jsonui::context scratch;
    CHECK(scratch.definitions().empty());
    CHECK(jsonui::value::Parse(
        R"({"namespace":"scratch","main":{"type":"screen","controls":[{"label":{"type":"label","text":"Standalone UI","size":[80,12]}},{"icon":{"type":"image","size":[16,16],"texture":"textures/ui/icon"}}]}})",
        val, error));
    auto independent = scratch.create_document(val, "scratch.main");
    const auto& independent_frame = independent.layout({320, 180});
    CHECK(independent_frame.controls.size() == 3);
    CHECK(independent_frame.draws.size() == 2);
    CHECK(independent_frame.controls[1].text == "Standalone UI");
    CHECK(scratch.definitions().empty());
    CHECK(independent.report().missingControls.empty());
    CHECK(jsonui::value::Parse(R"JSON({
        "namespace":"ignore_gate",
        "hidden_template":{"type":"panel","ignored":true},
        "page":{"type":"screen","$outer_hide":true,"$outer_show":false,"controls":[
            {"local_false":{"type":"unused_type","ignored":"$outer_hide","$outer_hide":false}},
            {"local_true":{"type":"label","ignored":"$outer_show","$outer_show":true,
                           "controls":[{"descendant":{"type":"unused_type","ignored":"$outer_show"}}]}},
            {"conditional_true":{"type":"label","ignored":"$outer_show","variables":{"$outer_show":true}}},
            {"null_override@hidden_template":{"ignored":null}},
            {"false_override@hidden_template":{"ignored":false}},
            {"signed":{"type":"unused_type","ignored":-2}},
            {"unsigned":{"type":"unused_type","ignored":9223372036854775808}},
            {"zero":{"type":"panel","ignored":0}},
            {"float":{"type":"panel","ignored":1.0}},
            {"string":{"type":"panel","ignored":"true"}},
            {"array":{"type":"panel","ignored":[true]}},
            {"object":{"type":"panel","ignored":{"value":true}}},
            {"expression":{"type":"unused_type","ignored":"(2 > 1)"}},
            {"bound_value":{"type":"panel","ignored":"#hidden"}},
            {"bound_expression":{"type":"panel","ignored":"(not #shown)"}}
        ]}
    })JSON",
                               val, error));
    auto ignore = scratch.create_document(val, "ignore_gate.page");
    ignore.set("#hidden", jsonui::value(true));
    ignore.set("#shown", jsonui::value(false));
    const auto& ignoredFrame = ignore.layout({320, 180});
    const auto present = [&](std::string_view id) {
        return std::ranges::any_of(ignoredFrame.controls, [&](const auto& control) {
            return control.id == id && !control.properties.Find("ignored");
        });
    };
    CHECK(ignoredFrame.controls.size() == 11 && ignore.report().invalidControls.empty());
    CHECK(present("local_true") && present("conditional_true") && present("false_override"));
    CHECK(present("zero") && present("float") && present("string") && present("array") && present("object"));
    CHECK(present("bound_value") && present("bound_expression"));
    CHECK(jsonui::value::Parse(R"JSON({
        "namespace":"gates",
        "page":{"type":"screen","controls":[
            {"published":{"type":"label","text":"Published","ignored":"(not $published)","$published":true}},
            {"draft":{"type":"label","text":"Draft","ignored":"$published"}},
            {"reference":{"type":"label","text":"Reference","ignored":"(#ready and true)"}},
            {"empty_comparison":{"type":"label","text":"Literal reference","ignored":"(#ready = '')"}},
            {"status":{"type":"label","text":"$status","$status":"Available","variables":[
                {"requires":"(not $published)","$status":"Unavailable"},
                {"requires":"$unconfigured","$status":"Misconfigured"},
                {"requires":"(not '$unconfigured')","$status":"Wrong literal"}
            ]}}
        ]}
    })JSON",
                               val, error));
    auto gates = scratch.create_document(val, "gates.page");
    gates.set("#ready", jsonui::value(false));
    const auto& unpublished = gates.layout({320, 180});
    CHECK(unpublished.controls.size() == 4);
    CHECK(unpublished.controls[1].id == "draft");
    CHECK(unpublished.controls[2].id == "empty_comparison");
    CHECK(unpublished.controls[3].text == "Unavailable");
    CHECK(gates.report().unresolvedVariables.contains("$published"));
    CHECK(gates.report().unresolvedVariables.contains("$unconfigured"));
    gates.set_variable("$published", jsonui::value(true));
    const auto& published = gates.layout({320, 180});
    CHECK(published.controls.size() == 4);
    CHECK(published.controls[1].id == "published");
    CHECK(published.controls[2].id == "empty_comparison");
    CHECK(published.controls[3].text == "Available");
    CHECK(!gates.report().unresolvedVariables.contains("$published"));
    CHECK(gates.unset_variable("$published"));
    CHECK(gates.layout({320, 180}).controls[1].id == "draft");
    CHECK(jsonui::value::Parse(R"JSON({
        "namespace":"tally",
        "page":{"type":"screen","$limit":2147483648,"$tiny":0.000023,"$subnormal":1.401298464324817e-45,"controls":[
            {"open":{"type":"label","ignored":"(true or false and false)","text":"('ready ' + (+true))"}},
            {"closed":{"type":"label","ignored":"(true or (false and false))","text":"Closed"}},
            {"limit":{"type":"label","text":"('limit ' + $limit)"}},
            {"literal":{"type":"label","text":"('literal ' + -2147483648)"}},
            {"exponent":{"type":"label","text":"('signed exponent ' + (1e-2))"}},
            {"tiny":{"type":"label","text":"('typed ' + ($tiny = .000023))"}},
            {"subnormal":{"type":"label","text":"('nonzero ' + ($subnormal > 0))"}}
        ]}
    })JSON",
                               val, error));
    auto tally = scratch.create_document(val, "tally.page");
    const auto& tallyFrame = tally.layout({320, 180});
    CHECK(tallyFrame.controls.size() == 7);
    CHECK(tallyFrame.controls[1].text == "ready 1");
    CHECK(tallyFrame.controls[2].text == "limit -2147483648");
    CHECK(tallyFrame.controls[3].text == "literal ");
    CHECK(tallyFrame.controls[4].text == "signed exponent -1");
    CHECK(tallyFrame.controls[5].text == "typed true");
    CHECK(tallyFrame.controls[6].text == "nonzero true");
    CHECK(jsonui::value::Parse(R"JSON({
        "namespace":"exhibit",
        "page":{"type":"screen","$count":4,"$decoy":"Substituted",
            "$expression|default":{"__string":true,"__rawtext":true,"value":"(1 + 2)"},
            "$reference":{"__string":true,"__rawtext":true,"value":"#caption"},
            "$variable":{"__string":true,"__rawtext":true,"value":"$decoy"},
            "$variable_alias":"$variable",
            "$computed":{"__string":true,"__rawtext":false,"value":"('Gallery ' + $count)"},
            "$ignored_text":{"__string":true,"__rawtext":true,"value":"(true)"},
            "$ordinary":{"__string":1,"value":"Object"},
            "$number":{"__string":true,"value":7},
            "controls":[
                {"expression":{"type":"label","text":"$expression","localize":false}},
                {"reference":{"type":"label","text":"$reference","localize":false}},
                {"variable":{"type":"label","text":"$variable_alias","localize":false}},
                {"computed":{"type":"label","text":"$computed","localize":false}},
                {"ignored":{"type":"label","text":"Visible","ignored":"$ignored_text"}},
                {"metadata":{"type":"panel","property_bag":{"#ordinary":"$ordinary","#number":"$number"}}}
            ]
        }
    })JSON",
                               val, error));
    auto exhibit = scratch.create_document(val, "exhibit.page");
    exhibit.set("#caption", jsonui::value("Expanded"));
    const auto& gallery = exhibit.layout({320, 180});
    CHECK(gallery.controls.size() == 7);
    CHECK(gallery.controls[1].text == "(1 + 2)");
    CHECK(gallery.controls[2].text == "#caption");
    CHECK(gallery.controls[3].text == "$decoy");
    CHECK(gallery.controls[4].text == "Gallery 4");
    CHECK(gallery.controls[5].text == "Visible");
    const auto* ordinary = gallery.controls[6].property_bag.Find("#ordinary");
    const auto* number = gallery.controls[6].property_bag.Find("#number");
    CHECK(ordinary && ordinary->IsObject() && ordinary->Find("value")->string == "Object");
    CHECK(number && number->Integer() == 7);
    exhibit.set_variable("$expression", jsonui::value::MakeLiteralString("(1 + 2)"));
    CHECK(exhibit.layout({320, 180}).controls[1].text == "(1 + 2)");
    exhibit.set_variable("$expression", jsonui::value("(1 + 2)"));
    CHECK(exhibit.layout({320, 180}).controls[1].text.empty());
    CHECK(jsonui::value::Parse(R"({
        "namespace":"type_check",
        "base":{"type":"label","text":"Inherited"},
        "parts":{"size":[8,8]},
        "variant":{"type":"$kind","text":"Generated"},
        "invalid_root":{"type":"spinning_text","controls":[{"orphan":{"type":"label"}}]},
        "page":{"type":"screen","controls":[
            {"inherited@type_check.base":{}},
            {"composed@type_check.parts":{"type":"image","texture":"textures/card"}},
            {"unsupported":{"type":"spinning_text","controls":[{"discarded":{"type":"label"}}]}},
            {"uppercase":{"type":"Panel"}},
            {"untyped":{"size":[9,9]}},
            {"number":{"type":42}},
            {"ignored":{"type":"spinning_text","ignored":true}},
            {"list":{"type":"panel","factory":{"name":"cards","control_ids":{
                "fixed":"type_check.invalid_root",
                "variable":"type_check.variant"
            }}}}
        ]}
    })",
                               val, error));
    auto validated = scratch.create_document(val, "type_check.page");
    const auto& accepted = validated.layout({320, 180});
    CHECK(accepted.controls.size() == 4 && accepted.draws.size() == 2);
    CHECK(accepted.controls[1].id == "inherited" && accepted.controls[1].text == "Inherited");
    CHECK(accepted.controls[2].id == "composed" && accepted.controls[2].type == "image");
    CHECK(validated.report().invalidControls.size() == 4);
    CHECK(validated.report().invalidControls.contains(
        "type_check.page/unsupported: Unknown control type 'spinning_text'"));
    CHECK(validated.report().invalidControls.contains(
        "type_check.page/uppercase: Unknown control type 'Panel'"));
    CHECK(validated.report().invalidControls.contains("type_check.page/untyped: Control type is missing"));
    CHECK(
        validated.report().invalidControls.contains("type_check.page/number: Control type must be a string"));

    auto invalidRoot = scratch.create_document(val, "type_check.invalid_root");
    CHECK(invalidRoot.layout({320, 180}).controls.empty() &&
          invalidRoot.report().invalidControls.size() == 1);
    jsonui::factory_item fixed, variable;
    fixed.id = "fixed";
    variable.id = "variable";
    variable.vars.emplace("$kind", jsonui::value("spinning_text"));
    validated.set_factory("cards", {fixed, variable});
    CHECK(validated.layout({320, 180}).controls.size() == 4);
    CHECK(validated.report().invalidControls.size() == 6);
    CHECK(validated.report().invalidControls.contains(
        "type_check.page/list/invalid_root: Unknown control type 'spinning_text'"));
    CHECK(validated.report().invalidControls.contains(
        "type_check.page/list/variant: Unknown control type 'spinning_text'"));
    variable.vars.insert_or_assign("$kind", jsonui::value("label"));
    validated.set_factory("cards", {fixed, variable});
    const auto& generated = validated.layout({320, 180});
    CHECK(generated.controls.size() == 5 && generated.controls.back().text == "Generated");
    CHECK(validated.report().invalidControls.size() == 5);
    validated.set_factory("cards", {variable});
    CHECK(validated.layout({320, 180}).controls.size() == 5 &&
          validated.report().invalidControls.size() == 4);

    CHECK(jsonui::value::Parse(R"({
        "namespace":"registry",
        "page":{"type":"screen","controls":[
            {"widget_factory":{"type":"factory"}},{"title":{"type":"label"}},{"button":{"type":"button"}},
            {"panel":{"type":"panel"}},{"grid":{"type":"grid"}},{"panel_rows":{"type":"collection_panel"}},
            {"input":{"type":"input_panel"}},{"custom":{"type":"custom"}},{"image":{"type":"image"}},
            {"toggle":{"type":"toggle"}},{"dropdown":{"type":"dropdown"}},{"entry":{"type":"edit_box"}},
            {"slider":{"type":"slider"}},{"thumb":{"type":"slider_box"}},{"stack":{"type":"stack_panel"}},
            {"scroll":{"type":"scroll_view"}},{"scroll_thumb":{"type":"scrollbar_box"}},
            {"track":{"type":"scroll_track"}},{"pages":{"type":"grid_page_indicator"}},
            {"label_pages":{"type":"label_cycler"}},{"image_pages":{"type":"image_cycler"}},
            {"wheel":{"type":"selection_wheel","state_controls":[]}},{"help":{"type":"tooltip_trigger"}}
        ]}
    })",
                               val, error));
    auto registry = scratch.create_document(val, "registry.page");
    CHECK(registry.layout({320, 180}).controls.size() == 24);
    CHECK(registry.report().invalidControls.empty());

    CHECK(jsonui::value::Parse(R"({
        "namespace":"waypoint",
        "caption":{"type":"label","text":"$caption","$caption|default":"Trail","size":[32,10]},
        "swatch":{"type":"image","texture":"textures/trail","size":[32,10]},
        "variant@$appearance":{},
        "indirect@waypoint.variant":{"offset":[0,3]},
        "page":{"type":"screen","$scope":"waypoint.","$reference":"caption",
            "$name":"step","$node.name":"sign","$missing":"caption",
            "$number":42,"$caption":"Waypoint","controls":[
                {"$node.name@waypoint.indirect":{}},
                {"$name@$scope$reference":{"text":"Direct"}},
                {"rejected@$missing.suffix":{}},
                {"numeric@$number":{"type":"label","text":"Numeric reference kept literal"}},
                {"local@.caption":{"text":"Local namespace"}}
            ]}
    })",
                               val, error));
    auto waypoint =
        scratch.create_document(val, "waypoint.page", {{"$appearance", jsonui::value("waypoint.caption")}});
    const auto& navigation = waypoint.layout({320, 180});
    CHECK(navigation.controls.size() == 5 && navigation.draws.size() == 4);
    CHECK(navigation.controls[1].id == "sign" && navigation.controls[1].text == "Waypoint" &&
          navigation.controls[1].bounds.y == 88);
    CHECK(navigation.controls[2].id == "step" && navigation.controls[2].text == "Direct");
    CHECK(navigation.controls[3].id == "numeric");
    CHECK(navigation.controls[4].id == "local" && navigation.controls[4].text == "Local namespace");
    CHECK(waypoint.report().unresolvedVariables.contains("$missing.suffix"));
    CHECK(waypoint.report().unresolvedVariables.contains("$number"));
    CHECK(waypoint.report().missingControls.contains("waypoint.$number"));
    CHECK(waypoint.report().invalidControls.size() == 1);
    waypoint.set_variable("$appearance", jsonui::value("waypoint.swatch"));
    const auto& alternate = waypoint.layout({320, 180});
    CHECK(alternate.controls[1].id == "sign" && alternate.controls[1].type == "image" &&
          alternate.controls[1].properties.Find("texture")->StringOr("") == "textures/trail");

    CHECK(jsonui::value::Parse(R"({
        "namespace":"notice",
        "caption":{"type":"label","text":"Hours"},
        "true":{"type":"label","text":"Open"},
        "page":{"type":"screen","$style":42,"$style|default":"notice.caption",
            "$state":false,"$state|default":true,"$empty|default":7,"$inherited":"notice.caption",
            "controls":[
                {"caption@$style":{}},
                {"open@$state":{}},
                {"plain@$empty":{"type":"label","text":"Walk in"}},
                {"pack_fallback@$notice_style":{}},
                {"board":{"type":"panel","$inherited":false,"controls":[
                    {"inherited@$inherited":{}}]}}
            ]}
    })",
                               val, error));
    auto notice = ctx.create_document(val, "notice.page");
    const auto& posted = notice.layout({320, 180});
    CHECK(posted.controls.size() == 7);
    CHECK(posted.controls[1].text == "Hours" && posted.controls[2].text == "Open");
    CHECK(posted.controls[3].id == "plain" && posted.controls[3].text == "Walk in");
    CHECK(posted.controls[4].text == "Hours" && posted.controls[6].text == "Hours");
    CHECK(notice.report().invalidControls.empty() && notice.report().missingControls.empty());
    CHECK(notice.report().unresolvedVariables.empty());

    CHECK(jsonui::value::Parse(R"({
        "namespace":"station",
        "caption":{"type":"label","text":"$caption","$caption|default":"Closed",
            "variables":{"requires":"$open","$caption":"Open"}},
        "board":{"type":"panel","controls":[
            {"morning@caption":{"$open":true}},
            {"evening@caption":{"$open":false}},
            {"altered@caption":{"$open":true,"variables":{"requires":true,"$caption":"Delayed"}}},
            {"empty@caption":{"$open":true,"variables":[]}},
            {"omitted@caption":{"$open":true,"variables":null}},
            {"special":{"type":"label","text":"$caption","$caption|default":"Unknown",
                "variables":[null,{"requires":true,"$ready":true},
                                  {"requires":"$ready","$caption":"Express"},
                                  {"$caption":"Missing requirement"},
                                  {"requires":null,"$caption":"Null requirement"},
                                  {"requires":"","$caption":"Empty requirement"},
                                  {"requires":0,"$caption":"Zero requirement"}]}},
            {"text_requirement":{"type":"label","text":"$caption","$caption|default":"Unknown",
                "variables":{"requires":"false","$caption":"Text requirement"}}},
            {"invalid":{"type":"label","text":"$caption","$caption|default":"Local","variables":true}}
        ]}
    })",
                               val, error));
    auto station = scratch.create_document(val, "station.board");
    const auto& board = station.layout({320, 180});
    CHECK(board.controls.size() == 9);
    CHECK(board.controls[1].text == "Open");
    CHECK(board.controls[2].text == "Closed");
    CHECK(board.controls[3].text == "Delayed");
    CHECK(board.controls[4].text == "Closed");
    CHECK(board.controls[5].text == "Open");
    CHECK(board.controls[6].text == "Express");
    CHECK(board.controls[7].text == "Text requirement");
    CHECK(board.controls[8].text == "Local");

    CHECK(jsonui::value::Parse(R"({
        "namespace":"timetable",
        "label":{"type":"label","text":"$caption","$caption|default":"Scheduled"},
        "departure":{"type":"panel","$destination":"Harbor","$line":"Coast","controls":[
            {"local_default@label":{"$caption":null,"$caption|accent":"Decoration"}},
            {"inherited_explicit@label":{"text":"$destination","$destination":null,
                "$destination|default":"Airport"}},
            {"rebuilt_alias":{"type":"label","text":"$copy","$board":"Local","$copy":"$board"}},
            {"early_alias":{"type":"label","text":"$copy","$line":"Express","$copy":"$line"}},
            {"base_explicit@label":{"$caption|default":"Delayed","$caption":"Departed"}},
            {"null_default@label":{"$caption|default":null}},
            {"api_default@label":{"text":"$route","$route|default":"Circular"}},
            {"nonnull_false":{"type":"label","text":"$active","$active":false,"$active|default":"Active"}},
            {"numeric_zero":{"type":"label","text":"$stops","$stops":0,"$stops|default":"Unknown"}}
        ]}
    })",
                               val, error));
    auto departures = scratch.create_document(val, "timetable.departure", {{"$route", jsonui::value()}});
    const auto& departure = departures.layout({320, 180});
    CHECK(departure.controls.size() == 10);
    CHECK(departure.controls[1].text == "Scheduled");
    CHECK(departure.controls[2].text == "Harbor");
    CHECK(departure.controls[3].text == "Local");
    CHECK(departure.controls[4].text == "Coast");
    CHECK(departure.controls[5].text == "Departed");
    CHECK(departure.controls[6].text == "Scheduled");
    CHECK(departure.controls[7].text == "Circular");
    CHECK(departure.controls[8].text.empty() && departure.controls[9].text.empty());

    CHECK(jsonui::value::Parse(R"JSON({"namespace":"words","example":{"type":"screen",
        "$first-name":"D'Arcy","$folder":"a\\b","$count":9,"$amount":2.0,
        "$wide":18446744073709551615,"controls":[
            {"direct":{"type":"label","text":"$first-name"}},
            {"expression":{"type":"label","text":"($first-name + ' ' + $folder)"}},
            {"difference":{"type":"label","text":"('' + ($count-2))"}},
            {"translated":{"type":"label","text":"device_disconnected"}},
            {"literal":{"type":"label","text":"device_disconnected","localize":false}},
            {"shortened":{"type":"label","text":"('%. +4s' * 'workbench')"}},
            {"float":{"type":"label","text":"('amount: ' + $amount)"}},
            {"bound":{"type":"label","text":"('bound: ' + #quantity)","bindings":[{"binding_name":"#quantity"}]}},
            {"wide":{"type":"label","text":"('wide: ' + $wide)"}},
            {"number":{"type":"label","text":"('count: ' + (('1' + '2') * 2))"}},
            {"kept":{"type":"label","text":"Kept","ignored":"('n' + 'o')"}},
            {"excluded":{"type":"label","text":"Excluded","ignored":"('y' + 'es')"}},
            {"quoted":{"type":"label","text":"('literal $count and $missing; expanded ' + $count)"}}
        ]}})JSON",
                               val, error));
    auto words = scratch.create_document(val, "words.example");
    jsonui::services word_services;
    word_services.localize = [](const std::string& text) {
        return text == "device_disconnected" ? "Controller disconnected" : text;
    };
    words.set_services(std::move(word_services));
    words.set<"#quantity">(3);
    const auto& text_frame = words.layout({320, 180});
    CHECK(text_frame.controls.size() == 13);
    CHECK(text_frame.controls[1].text == "D'Arcy");
    CHECK(text_frame.controls[2].text == "D'Arcy a\\b");
    CHECK(text_frame.controls[3].text.empty());
    CHECK(text_frame.controls[4].text == "Controller disconnected");
    CHECK(text_frame.controls[5].text == "device_disconnected");
    CHECK(text_frame.controls[6].text == "work");
    CHECK(text_frame.controls[7].text == "amount: ");
    CHECK(text_frame.controls[8].text == "bound: 3");
    CHECK(text_frame.controls[9].text == "wide: -1");
    CHECK(text_frame.controls[10].text == "count: 24");
    CHECK(text_frame.controls[11].text == "Kept");
    CHECK(text_frame.controls[12].text == "literal $count and $missing; expanded 9");
    CHECK(!words.report().unresolvedVariables.contains("$missing"));
    words.set<"#quantity">(3.0);
    CHECK(words.layout({320, 180}).controls[8].text == "bound: ");
    CHECK(jsonui::value::Parse(R"JSON({
        "namespace":"legends",
        "page":{"type":"screen","controls":[
            {"floating_flag":{"type":"label","text":"guide.legend","localize":0.0,"shadow":0.5}},
            {"integer_flag":{"type":"label","text":"guide.legend","localize":0,"shadow":-1}},
            {"false_scale":{"type":"label","text":"Guide","font_scale_factor":false}},
            {"true_padding":{"type":"label","text":"First\nSecond","line_padding":true}},
            {"nontext":{"type":"label","text":{"caption":"Guide"}}},
            {"runtime":{"type":"label","text":"#caption","bindings":[{"binding_name":"#caption"}]}},
            {"available":{"type":"label","text":"Route","font_type":"MinecraftFive",
                          "backup_font_type":"MinecraftSeven","font_size":"small","font_scale_factor":1.5}},
            {"backup":{"type":"label","text":"Summit","font_type":"MinecraftTen",
                       "backup_font_type":"MinecraftSeven"}},
            {"unknown":{"type":"label","text":"Station","font_type":"Missing font",
                        "backup_font_type":"MinecraftFive"}},
            {"default":{"type":"label","text":"Camp","font_type":"default","backup_font_type":"MinecraftFive"}}
        ]}
    })JSON",
                               val, error));
    auto legends = scratch.create_document(val, "legends.page");
    jsonui::services legend_services;
    legend_services.localize = [](const std::string& key) {
        return key == "guide.legend" ? "Map legend" : key;
    };
    legend_services.resolveFont = [](jsonui::font_kind requested) {
        return requested == jsonui::font_kind::Ten ? jsonui::font_kind::Bitmap : requested;
    };
    legend_services.lineHeight = [](float scale, jsonui::font_kind font) {
        return (8 + static_cast<int>(font)) * scale;
    };
    legends.set_services(std::move(legend_services));
    legends.set("#caption", jsonui::value("Dynamic legend"));
    const auto& legendFrame = legends.layout({320, 180});
    CHECK(legendFrame.controls.size() == 11);
    CHECK(legendFrame.controls[1].text == "Map legend");
    CHECK(!legendFrame.controls[1].properties.Find("shadow")->BoolOr(true));
    CHECK(legendFrame.controls[2].text == "guide.legend");
    CHECK(legendFrame.controls[2].properties.Find("shadow")->BoolOr(false));
    CHECK(legendFrame.controls[3].properties.Find("font_scale_factor")->NumberOr(1.0) == 0.0);
    CHECK(legendFrame.controls[4].bounds.height == 17);
    CHECK(legendFrame.controls[5].text.empty());
    CHECK(legendFrame.controls[6].text == "Dynamic legend");
    CHECK(legendFrame.controls[7].font == jsonui::font_kind::Five &&
          legendFrame.controls[7].bounds.height == 8.25f);
    CHECK(legendFrame.controls[8].font == jsonui::font_kind::Seven &&
          legendFrame.controls[8].bounds.height == 10.0f);
    CHECK(legendFrame.controls[9].font == jsonui::font_kind::Five);
    CHECK(legendFrame.controls[10].font == jsonui::font_kind::Bitmap);
    CHECK(legends.report().invalidControls.contains("legends.page/nontext: Label text must be a string"));
    CHECK(jsonui::value::Parse(R"({
        "namespace":"poster",
        "page":{"type":"screen","controls":[
            {"mat":{"type":"image","texture":"textures/probe","color":"black","grayscale":0.5,"bilinear":-1}},
            {"title":{"type":"label","text":"Observatory","color":"grey","locked_color":null}},
            {"marker":{"type":"label","text":"Dial","color":[true,"half",null]}},
            {"accent":{"type":"image","texture":"textures/probe","color":"#pigment","bilinear":"true",
                "bindings":[{"binding_name":"#pigment"},
                            {"binding_name":"#desaturated","binding_name_override":"#grayscale"}]}},
            {"unrecognized":{"type":"label","text":"Date","color":"RED"}}
        ]}
    })",
                               val, error));
    auto poster = scratch.create_document(val, "poster.page");
    poster.set("#pigment", jsonui::value("cyan"));
    auto colorOf = [&](std::size_t i, const char* property = "color") {
        const auto* color = poster.layout({320, 180}).controls.at(i).properties.Find(property);
        std::vector<double> channels;
        if (color && color->IsArray())
            for (const auto& channel : color->array)
                channels.push_back(channel.NumberOr(-1));
        return channels;
    };
    CHECK(colorOf(1) == std::vector<double>({0, 0, 0, 1}));
    CHECK(colorOf(2) == std::vector<double>({0.5, 0.5, 0.5, 1}));
    CHECK(colorOf(2, "locked_color") == colorOf(2));
    CHECK(colorOf(3) == std::vector<double>({1, 0, 0, 1}));
    CHECK(colorOf(4) == std::vector<double>({0, 1, 1, 1}));
    CHECK(colorOf(5) == std::vector<double>({1, 1, 1, 1}));
    const auto& posterFrame = poster.layout({320, 180});
    CHECK(!posterFrame.controls.at(1).properties.Find("grayscale")->BoolOr(true));
    CHECK(posterFrame.controls.at(1).properties.Find("bilinear")->BoolOr(false));
    CHECK(!posterFrame.controls.at(4).properties.Find("bilinear")->BoolOr(true));
    poster.set("#desaturated", jsonui::value(2));
    CHECK(poster.layout({320, 180}).controls.at(4).properties.Find("grayscale")->BoolOr(false));
    poster.set("#pigment", jsonui::value("nil"));
    CHECK(colorOf(4) == std::vector<double>({0, 0, 0, 0}));
    poster.set("#pigment", jsonui::value("orange"));
    CHECK(colorOf(4) == std::vector<double>({0.85f, 0.5f, 0.2f, 1}));

    CHECK(jsonui::value::Parse(
        R"({"namespace":"scratch","main":{"type":"panel","controls":[{"caption@demo.template":{}}]}})", val,
        error));
    auto overlay = ctx.create_document(std::move(val), "scratch.main");
    overlay.set<"#name">("Live edit");
    CHECK(overlay.layout({320, 180}).controls[1].text == "Live edit");
    CHECK(ctx.definitions().size() == 2);

    const auto archived = dir / "archived";
    fs::create_directories(archived / "__brarchive/ui");
    write_archive(
        archived / "__brarchive/ui.brarchive",
        {{"_ui_defs.json", R"({"ui_defs":["ui/screen.json","ui/parts/caption.json"]})"},
         {"_global_variables.json", R"({"$left":7})"},
         {"screen.json",
          R"({"namespace":"probe","page":{"type":"screen","controls":[{"name@parts.caption":{}}]}})"},
         {"unused.json", R"({"namespace":"unused","page":{"type":"screen"}})"}});
    const auto section = archived / "__brarchive/ui/parts.brarchive";
    write_archive(
        section,
        {{"caption.json",
          R"({"namespace":"parts","caption":{"type":"label","text":"Packed","anchor_from":"top_left","anchor_to":"top_left","offset":["$left",0]}})"}});
    CHECK(ctx.load_pack(archived));
    CHECK(ctx.diagnostics().empty());
    CHECK(ctx.definitions().size() == 2);
    CHECK(!ctx.changed());
    auto archived_screen = ctx.create("probe.page");
    const auto& packed_frame = archived_screen.layout({320, 180});
    CHECK(packed_frame.controls.size() == 2);
    CHECK(packed_frame.controls[1].text == "Packed" && packed_frame.controls[1].bounds.x == 7);

    fs::create_directories(archived / "ui/parts");
    std::ofstream(archived / "ui/parts/caption.json")
        << R"({"namespace":"parts","caption":{"type":"label","text":"Loose"}})";
    CHECK(ctx.changed());
    CHECK(ctx.reload());
    CHECK(ctx.create("probe.page").layout({320, 180}).controls[1].text == "Loose");

    fs::remove(archived / "ui/parts/caption.json");
    write_archive(
        section,
        {{"caption.json", R"({"namespace":"parts","caption":{"type":"label","text":"Updated archive"}})"}});
    CHECK(ctx.changed());
    CHECK(ctx.reload());
    CHECK(ctx.create("probe.page").layout({320, 180}).controls[1].text == "Updated archive");
    CHECK(!ctx.changed());

    std::ofstream(section, std::ios::binary | std::ios::trunc) << "broken archive";
    CHECK(ctx.changed());
    CHECK(ctx.reload());
    CHECK(!ctx.diagnostics().empty());
    CHECK(ctx.definitions().size() == 1);

    const auto external = dir / "external.brarchive";
    write_archive(external, {{"caption.json", R"({"namespace":"parts","caption":{"type":"label"}})"}});
    fs::remove(section);
    std::error_code symlink_error;
    fs::create_symlink(external, section, symlink_error);
    if (!symlink_error) {
        CHECK(ctx.reload());
        CHECK(!ctx.diagnostics().empty());
        CHECK(ctx.definitions().size() == 1);
    }
    jsonui::value offset_doc;
    std::string offset_error;
    CHECK(jsonui::value::Parse(R"({
        "namespace":"offset_probe",
        "page":{"type":"screen","controls":[
            {"authored@box":{"offset":[7,-3]}},
            {"bound@box":{"offset":["25%",5],"bindings":[
                {"binding_name":"#test_offset","binding_name_override":"#offset"}
            ]}},
            {"default_bag@box":{"offset":[16,20],"property_bag":{"#offset":[3,4,50]}}},
            {"stack":{"type":"stack_panel","orientation":"horizontal","size":[80,10],
                      "anchor_from":"top_left","anchor_to":"top_left","controls":[
                {"first@box":{}},{"second@box":{"property_bag":{"#offset":[2,1]}}}
            ]}}
        ]},
        "box":{"type":"panel","size":[10,10],"anchor_from":"top_left","anchor_to":"top_left"}
    })",
                               offset_doc, offset_error));
    auto positioned = ctx.create_document(offset_doc, "offset_probe.page");
    const auto at = [&](std::size_t i, float x, float y) {
        const auto& bounds = positioned.layout({120, 80}).controls.at(i).bounds;
        return bounds.x == x && bounds.y == y;
    };
    CHECK(at(1, 7, -3) && at(2, 30, 5) && at(3, 3, 4) && at(6, 12, 1));
    jsonui::value offset;
    CHECK(jsonui::value::Parse("[6.5,-2.25]", offset, offset_error));
    positioned.set("#test_offset", offset);
    CHECK(at(2, 6.5f, -2.25f));
    CHECK(jsonui::value::Parse("[true]", offset, offset_error));
    positioned.set_control_property("page/authored", "#offset", offset);
    CHECK(at(1, 1, 0));
    CHECK(jsonui::value::Parse(R"(["50%",false])", offset, offset_error));
    positioned.set("#test_offset", offset);
    CHECK(at(2, 0, 0));
    positioned.set("#test_offset", 12);
    CHECK(at(2, 0, 0));
    positioned.set_control_property("page/authored", "#offset", jsonui::value());
    CHECK(at(1, 0, 0));
    CHECK(positioned.unset("#test_offset") && at(2, 0, 0));

    jsonui::value anchored_doc;
    CHECK(jsonui::value::Parse(R"({
        "namespace":"anchor_probe",
        "page":{"type":"screen","controls":[
            {"corner@peg":{
                "anchor_from":"bottom_right","anchor_to":"center","use_anchored_offset":true,
                "property_bag":{"#anchored_offset_value_x":0.25,"#anchored_offset_value_y":0.5},
                "bindings":[{"binding_name":"#corner_y","binding_name_override":"#anchored_offset_value_y"},
                            {"binding_name":"#absolute","binding_name_override":"#offset"}]
            }},
            {"top@peg":{
                "anchor_from":"top_middle","anchor_to":"bottom_right","use_anchored_offset":1,
                "bindings":[{"binding_name":"#top_y","binding_name_override":"#anchored_offset_value_y"}]
            }},
            {"disabled@peg":{
                "anchor_from":"top_left","anchor_to":"top_left","use_anchored_offset":false,
                "bindings":[{"binding_name":"#top_y","binding_name_override":"#anchored_offset_value_y"}]
            }}
        ]},
        "peg":{"type":"panel","size":[10,20],"offset":[3,4]}
    })",
                               anchored_doc, offset_error));
    auto anchored = ctx.create_document(anchored_doc, "anchor_probe.page");
    const auto anchor_at = [&](std::size_t i, float x, float y, jsonui::extent size = {200, 100}) {
        const auto& bounds = anchored.layout(size).controls.at(i).bounds;
        return bounds.x == x && bounds.y == y;
    };
    CHECK(anchor_at(1, 198, 94) && anchor_at(2, 93, -16) && anchor_at(3, 3, 4));
    anchored.set("#corner_y", .5);
    anchored.set("#top_y", .25);
    CHECK(anchor_at(1, 140, 30) && anchor_at(2, 98, 25) && anchor_at(3, 3, 4));
    CHECK(anchor_at(1, 230, 60, {320, 160}) && anchor_at(2, 158, 40, {320, 160}));
    anchored.set_control_property("page/corner", "#anchored_offset_value_x", jsonui::value("0.5"));
    CHECK(anchor_at(1, 140, 30));
    anchored.set("#corner_y", false);
    CHECK(anchor_at(1, 190, 80));
    CHECK(jsonui::value::Parse("[6,-7]", offset, offset_error));
    anchored.set("#absolute", offset);
    CHECK(anchor_at(1, 196, 73));
    anchored.set("#corner_y", 0);
    CHECK(anchor_at(1, 196, 73));
    anchored.set("#corner_y", true);
    CHECK(anchor_at(1, 190, -20));
    std::cout << "pack manifest, merge, template API, binding cache, hit-test, reload, JSONC checks passed\n";
}
