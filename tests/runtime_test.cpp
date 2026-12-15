#include <jsonui/jsonui.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <unordered_set>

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
const control& find(const frame& scene, std::string_view name, int index = -2) {
    const auto it = std::ranges::find_if(scene.controls, [&](const auto& node) {
        return node.id == name && (index == -2 || node.index == index);
    });
    if (it == scene.controls.end())
        throw std::runtime_error("missing control: " + std::string(name));
    return *it;
}

double number(const control& node, std::string_view key) {
    const auto* property = node.property_bag.Find(key);
    return property ? property->NumberOr(-9999) : -9999;
}

std::vector<std::string> paths(const frame& scene, std::string_view name) {
    std::vector<std::string> result;
    for (const auto& node : scene.controls)
        if (node.id == name)
            result.push_back(node.path);
    return result;
}
}

int main() {
    const auto dir =
        fs::temp_directory_path() /
        ("jsonui-runtime-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    struct cleanup {
        fs::path path;

        ~cleanup() {
            std::error_code error;
            fs::remove_all(path, error);
        }
    } guard{dir};

    fs::create_directories(dir);
    std::ofstream(dir / "runtime.json") << R"JSON({
      "namespace":"runtime",
      "row":{"type":"panel","size":[40,12],"property_bag":{"#local":0},"bindings":[
        {"binding_type":"collection","binding_collection_name":"rows","binding_name":"#amount","binding_name_override":"#frozen","binding_condition":"once"}],
        "controls":[{"nested":{"type":"toggle","size":[10,10],"property_bag":{"#toggle_state":false}}}]},
      "factory_item":{"type":"panel","size":[20,10],"controls":[{"factory_toggle":{"type":"toggle","size":[10,10],"property_bag":{"#local":0}}}]},
      "animated":{"type":"screen","anims":[{"anim_type":"alpha","from":"#start","to":"(#end / 2)","duration":1,"play_event":"start","resettable":true}],"bindings":[{"binding_name":"#start"},{"binding_name":"#end"}]},
      "main":{"type":"screen","controls":[
        {"parent":{"type":"panel","visible":"#shown","bindings":[{"binding_name":"#shown"}],"controls":[
          {"child":{"type":"panel","property_bag":{"#local":0,"#local_alias":"#local","#alias":"#later","#later":"(#current + 1)","#cycle_a":"#cycle_b","#cycle_b":"#cycle_a"},"bindings":[
            {"binding_name":"#sample","binding_name_override":"#current"},
            {"binding_name":"#sample","binding_name_override":"#once","binding_condition":"once"},
            {"binding_name":"#sample","binding_name_override":"#transition","binding_condition":"visibility_changed"},
            {"binding_name":"#sample","binding_name_override":"#on_enter","binding_condition":"visible"}]}}]}},
        {"grid":{"type":"grid","grid_dimensions":[1,3],"collection_name":"rows","grid_item_template":"runtime.row"}},
        {"factory":{"type":"panel","factory":{"name":"things","control_ids":{"a":"runtime.factory_item","b":"runtime.factory_item"}}}}
      ]}
    })JSON";
    context ctx;
    CHECK(ctx.load_ui_directories({dir}));
    auto screen = ctx.create<"runtime.main">();
    screen.set<"#shown">(true);
    screen.set<"#sample">(10);
    const extent view{320, 180};
    auto scene = [&]() -> const frame& {
        return screen.layout(view);
    };
    CHECK(number(find(scene(), "child"), "#alias") == 11);
    CHECK(number(find(scene(), "child"), "#once") == 10);
    CHECK(number(find(scene(), "child"), "#on_enter") == 10);
    auto childPath = find(scene(), "child").path;
    screen.set_control_property(childPath, "#local", value(42));
    screen.set<"#shown">(false);
    screen.set<"#sample">(20);
    CHECK(paths(scene(), "child").empty());
    screen.set<"#sample">(30);
    screen.set<"#shown">(true);
    CHECK(number(find(scene(), "child"), "#once") == 10);
    CHECK(number(find(scene(), "child"), "#on_enter") == 30);
    CHECK(number(find(scene(), "child"), "#transition") == 30);
    CHECK(number(find(scene(), "child"), "#local") == 42);
    CHECK(number(find(scene(), "child"), "#local_alias") == 42);
    CHECK(number(find(scene(), "child"), "#alias") == 31);
    CHECK(screen.unset("#sample"));
    CHECK(number(find(scene(), "child"), "#current") == 30);
    CHECK(number(find(scene(), "child"), "#alias") == 31);
    CHECK(!screen.unset("#sample"));

    auto row = [](std::string id, int amount) {
        return collection_row{std::move(id), {{"#amount", value(amount)}}};
    };
    screen.set_collection_rows("rows", {row("alpha", 1), row("beta", 2)});
    const auto alpha = find(scene(), "row", 0).path;
    const auto beta = find(scene(), "row", 1).path;
    CHECK(alpha != beta);
    screen.set_control_property(alpha, "#local", value(77));
    screen.set_collection_rows("rows", {row("beta", 20), row("alpha", 10)});
    CHECK(find(scene(), "row", 0).path == beta);
    CHECK(find(scene(), "row", 1).path == alpha);
    CHECK(number(find(scene(), "row", 1), "#local") == 77);
    CHECK(number(find(scene(), "row", 1), "#frozen") == 1);
    screen.set_collection_rows("rows", {row("beta", 21)});
    scene();
    screen.set_collection_rows("rows", {row("beta", 22), row("alpha", 99)});
    CHECK(number(find(scene(), "row", 1), "#local") == 0);
    CHECK(number(find(scene(), "row", 1), "#frozen") == 99);
    bool rejected = false;
    try {
        screen.set_collection_rows("rows", {row("dup", 1), row("dup", 2)});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);

    auto item = [](std::string selector, std::string identity) {
        factory_item result;
        result.id = std::move(selector);
        result.identity = std::move(identity);
        return result;
    };
    screen.set_factory("things", {item("a", "first"), item("a", "second"), item("b", "first")});
    auto before = paths(scene(), "factory_toggle");
    CHECK(before.size() == 3);
    CHECK(std::unordered_set<std::string>(before.begin(), before.end()).size() == 3);
    screen.set_control_property(before[0], "#local", value(88));
    screen.set_factory("things", {item("b", "first"), item("a", "second"), item("a", "first")});
    const auto after = paths(scene(), "factory_toggle");
    CHECK(after == std::vector<std::string>({before[2], before[1], before[0]}));
    auto read_path = [&](std::string_view path) {
        const auto& current = scene();
        const auto it = std::ranges::find_if(current.controls, [&](const auto& n) {
            return n.path == path;
        });
        return it == current.controls.end() ? -1.0 : number(*it, "#local");
    };
    CHECK(read_path(before[0]) == 88);
    CHECK(read_path(before[1]) == 0);
    screen.set_factory("things", {item("a", "second")});
    scene();
    screen.set_factory("things", {item("a", "first"), item("a", "second")});
    CHECK(read_path(before[0]) == 0);
    auto animated = ctx.create<"runtime.animated">();
    animated.set<"#start">(0.2);
    animated.set<"#end">(1.6);
    animated.fire("start");
    const auto alpha_value = [&]() {
        return animated.layout(view).controls.front().alpha;
    };
    CHECK(std::abs(alpha_value() - 0.2f) < 0.001f);
    animated.update(0.5);
    CHECK(std::abs(alpha_value() - 0.5f) < 0.001f);
    animated.set<"#end">(1.0);
    animated.update(0.5);
    CHECK(std::abs(alpha_value() - 0.8f) < 0.001f);
    animated.fire("start");
    CHECK(std::abs(alpha_value() - 0.2f) < 0.001f);
    animated.update(1);
    CHECK(std::abs(alpha_value() - 0.5f) < 0.001f);

    value factoryDocument;
    std::string factoryError;
    CHECK(value::Parse(R"({
        "namespace":"mailroom",
        "parcel":{"type":"image","size":[9,5]},
        "letter":{"type":"image","size":[7,5]},
        "shelf":{"type":"stack_panel","controls":[{"marker_a":{"type":"panel","size":[3,5]}},
            {"marker_b":{"type":"panel","size":[3,5]}}],
            "factory":{"name":"delivery","control_ids":{"large":"mailroom.parcel","small":"mailroom.letter"}}},
        "front@mailroom.shelf":{"factory":{"name":"delivery","insert_location":"front",
            "control_ids":{"large":"mailroom.parcel","small":"mailroom.letter"}}},
        "bounded_front@mailroom.shelf":{"factory":{"name":"delivery","insert_location":"front","max_children_size":3,
            "control_ids":{"large":"mailroom.parcel","small":"mailroom.letter"}}},
        "bounded_back@mailroom.shelf":{"factory":{"name":"delivery","max_children_size":3,
            "control_ids":{"large":"mailroom.parcel","small":"mailroom.letter"}}},
        "zero@mailroom.shelf":{"factory":{"name":"delivery","max_children_size":0,
            "control_ids":{"large":"mailroom.parcel","small":"mailroom.letter"}}},
        "negative@mailroom.shelf":{"factory":{"name":"delivery","max_children_size":-2,
            "control_ids":{"large":"mailroom.parcel","small":"mailroom.letter"}}},
        "float@mailroom.shelf":{"factory":{"name":"delivery","max_children_size":1.0,"insert_location":"Front",
            "control_ids":{"large":"mailroom.parcel","small":"mailroom.letter"}}},
        "batch":{"type":"stack_panel","controls":[{"marker_a":{"type":"panel"}}],
            "property_bag":{"#collection_length":2},"factory":{"name":"delivery","insert_location":"front",
                "control_ids":{"large":"mailroom.parcel"}}},
        "selected":{"type":"stack_panel","controls":[{"marker_a":{"type":"panel"}}],
            "property_bag":{"#collection_length":["small","unknown","large"]},
            "factory":{"name":"delivery","insert_location":"front",
                "control_ids":{"large":"mailroom.parcel","small":"mailroom.letter"}}},
        "direct":{"type":"factory","insert_location":"front","control_ids":{"large":"mailroom.parcel"},
            "size":[0,0],"factory":{"name":"delivery","max_children_size":1,
                "control_ids":{"large":"mailroom.letter"}}},
        "direct_page":{"type":"stack_panel","controls":[{"marker_a":{"type":"panel"}},
            {"direct@mailroom.direct":{}}]},
        "direct_bound_page":{"type":"stack_panel","controls":[{"marker_a":{"type":"panel"}},
            {"direct@mailroom.direct":{"max_children_size":1}}]},
        "inner":{"type":"factory","insert_location":"front","control_ids":{"large":"mailroom.parcel"}},
        "nested_page":{"type":"stack_panel","controls":[{"outer":{"type":"factory",
            "control_ids":{"inner":"mailroom.inner"}}}]}
    })",
                       factoryDocument, factoryError));
    const auto childOrder = [](const frame& frame) {
        std::vector<std::string> ids;
        for (const auto& node : frame.controls)
            if (node.parent_index == 0)
                ids.push_back(node.id);
        return ids;
    };
    const auto delivery = [&](std::string_view reference, std::string_view name = "delivery") {
        auto shelf = ctx.create_document(factoryDocument, reference);
        shelf.set_factory(name, {item("large", "a"), item("small", "b")});
        return childOrder(shelf.layout(view));
    };
    const std::vector<std::string> tail{"marker_a", "marker_b", "parcel", "letter"};
    CHECK(delivery("mailroom.shelf") == tail);
    CHECK(delivery("mailroom.front") ==
          std::vector<std::string>({"parcel", "letter", "marker_a", "marker_b"}));
    CHECK(delivery("mailroom.bounded_front") == std::vector<std::string>({"parcel", "letter", "marker_a"}));
    CHECK(delivery("mailroom.bounded_back") == std::vector<std::string>({"marker_b", "parcel", "letter"}));
    CHECK(delivery("mailroom.zero") == tail);
    CHECK(delivery("mailroom.negative") == tail);
    CHECK(delivery("mailroom.float") == tail);
    CHECK(delivery("mailroom.batch") == std::vector<std::string>({"parcel", "parcel", "marker_a"}));
    CHECK(delivery("mailroom.selected") == std::vector<std::string>({"letter", "parcel", "marker_a"}));
    CHECK(delivery("mailroom.direct_page", "direct") ==
          std::vector<std::string>({"parcel", "marker_a", "direct"}));
    CHECK(delivery("mailroom.direct_bound_page", "direct") == std::vector<std::string>({"parcel"}));
    auto nested = ctx.create_document(factoryDocument, "mailroom.nested_page");
    nested.set_factory("outer", {item("inner", "a")});
    nested.set_factory("inner", {item("large", "a")});
    CHECK(childOrder(nested.layout(view)) == std::vector<std::string>({"parcel", "outer", "inner"}));

    value variableFactoryDocument;
    CHECK(value::Parse(R"UI({
        "namespace":"dispatch",
        "first":{"type":"label","text":"First choice","localize":false},
        "second":{"type":"label","text":"Second choice","localize":false},
        "ticket":{"type":"panel","size":"$ticket_size","$private|default":"public",
            "$part|default":"dispatch.first","controls":[
                {"heading":{"type":"label","localize":false,"text":"($color + ':' + $private)"}},
                {"payload@$part":{}}
            ]},
        "page":{"type":"stack_panel","$theme":"amber","$color":"$theme","$ticket_size":[32,11],
            "$private":"parent only","$forwarded":["$color","$ticket_size"],
            "factory":{"name":"dispatch","factory_variables":"$forwarded","control_ids":{"row":"dispatch.ticket"}}},
        "clone_page":{"type":"panel","factory":{"name":"clone","control_name":"receipt@dispatch.first",
            "control_ids":{"different":"dispatch.second"}}},
        "carrier":{"type":"panel","$color":"amber","$ticket_size":[32,11],
            "variables":[{"requires":"#change","$color":"green"}],
            "factory":{"name":"inside","factory_variables":["$color","$ticket_size"],
                "control_ids":{"row":"dispatch.ticket"}}},
        "carrier_page":{"type":"panel","factory":{"name":"outside","control_ids":{"carrier":"dispatch.carrier"}}}
    })UI",
                       variableFactoryDocument, factoryError));
    auto dispatch = ctx.create_document(variableFactoryDocument, "dispatch.page");
    value suppliedSize;
    CHECK(value::Parse("[70,40]", suppliedSize, factoryError));
    const auto ticket = [&](std::string identity, const char* part) {
        auto entry = item("row", std::move(identity));
        entry.vars = {{"$color", value("blue")}, {"$ticket_size", suppliedSize}, {"$part", value(part)}};
        return entry;
    };
    dispatch.set_factory("dispatch", {ticket("one", "dispatch.second"), ticket("two", "dispatch.first")});
    const auto& tickets = dispatch.layout(view);
    std::vector<std::string> headlines, choices;
    for (const auto& cell : tickets.controls) {
        if (cell.id == "heading")
            headlines.push_back(cell.text);
        if (cell.id == "payload")
            choices.push_back(cell.text);
    }
    CHECK(headlines == std::vector<std::string>({"amber:public", "amber:public"}));
    CHECK(choices == std::vector<std::string>({"Second choice", "First choice"}));
    CHECK(find(tickets, "ticket").bounds.width == 32 && find(tickets, "ticket").bounds.height == 11);
    const auto previousTicket = paths(tickets, "ticket").front();
    dispatch.set_factory("dispatch", {ticket("one", "dispatch.first")});
    const auto& revised = dispatch.layout(view);
    CHECK(paths(revised, "ticket") == std::vector<std::string>({previousTicket}));
    CHECK(find(revised, "payload").text == "First choice");
    auto clone = ctx.create_document(variableFactoryDocument, "dispatch.clone_page");
    clone.set_factory("clone", {item("different", "a"), item("unlisted", "b")});
    CHECK(childOrder(clone.layout(view)) == std::vector<std::string>({"receipt", "receipt"}));
    auto conditional = ctx.create_document(variableFactoryDocument, "dispatch.carrier_page");
    auto carrier = item("carrier", "a");
    carrier.collection = "conditions";
    carrier.index = 0;
    conditional.set_factory("outside", {carrier});
    conditional.set_factory("inside", {item("row", "a")});
    conditional.set_collection("conditions", {{{"#change", value(true)}}});
    CHECK(find(conditional.layout(view), "heading").text == "green:public");
    conditional.set_collection("conditions", {{{"#change", value(false)}}});
    CHECK(find(conditional.layout(view), "heading").text == "amber:public");

    value templateDocument;
    CHECK(value::Parse(R"({
        "namespace":"museum",
        "label":{"type":"label","text":"Display label","size":[40,8]},
        "page":{"type":"screen","controls":[
            {"@museum.label":{}},
            {"grid":{"type":"grid","grid_dimensions":[1,1],"grid_item_template":"plate@museum.label"}},
            {"anonymous":{"type":"grid","grid_dimensions":[1,1],"grid_item_template":"@museum.label"}},
            {"dynamic":{"type":"panel","factory":{"name":"exhibits",
                "control_ids":{"row":"@museum.label","caption":"caption@museum.label"}}}},
            {"copier":{"type":"panel","factory":{"name":"copies","control_name":"@museum.label"}}}
        ]}
    })",
                       templateDocument, factoryError));
    auto museum = ctx.create_document(templateDocument, "museum.page");
    auto renamedRow = item("row", "second");
    renamedRow.name = "renamed_row";
    auto renamedCopy = item("unused", "second");
    renamedCopy.name = "renamed_copy";
    museum.set_factory("exhibits", {item("row", "first"), renamedRow, item("caption", "third")});
    museum.set_factory("copies", {item("unused", "first"), renamedCopy});
    const auto& exhibits = museum.layout(view);
    CHECK(paths(exhibits, "{ui_control}").size() == 4);
    CHECK(find(exhibits, "plate").text == "Display label");
    CHECK(find(exhibits, "caption").text == "Display label");
    CHECK(find(exhibits, "renamed_row").text == "Display label");
    CHECK(find(exhibits, "renamed_copy").text == "Display label");
    CHECK(paths(exhibits, "row").empty() && paths(exhibits, "label").empty());
    CHECK(museum.report().missingControls.empty() && museum.report().invalidControls.empty());

    value childBagDocument;
    std::string childBagError;
    CHECK(value::Parse(R"UI({
        "namespace":"nursery",
        "tag":{"type":"label","size":[18,8],"text":"#crop","localize":false},
        "orchard":{"type":"screen","$crop_name":"Apricot","property_bag":{"#private_note":"owner"},
            "property_bag_for_children":{"#crop":"$crop_name","#shade":7,"#flag":true,
                "#sample":[2,9],"#metadata":{"organic":true},"#literal":"#source_name","#math":"(2 + 5)"},
            "controls":[
                {"bed":{"type":"panel","property_bag":{"#crop":"Pear","#shade":0,"#flag":false,"#sample":null},
                    "property_bag_for_children":{"#crop":null,"#shade":3},"controls":[
                        {"label@nursery.tag":{"bindings":[{"binding_name":"#seasonal_crop","binding_name_override":"#crop"}]}}]}},
                {"bench":{"type":"grid","grid_dimensions":[2,1],"grid_item_template":"nursery.tag",
                    "property_bag_for_children":{"#crop":"Lime"}}},
                {"row":{"type":"grid","grid_fill_direction":"horizontal","size":[48,10],
                    "grid_item_template":"nursery.tag","property_bag_for_children":{"#crop":"Fig"}}},
                {"drawer":{"type":"panel","factory":{"name":"drawer","control_ids":{"row":"drawer_tag@nursery.tag"}},
                    "property_bag_for_children":{"#crop":"Plum"}}},
                {"pack":{"type":"factory","control_name":"pack_tag@nursery.tag",
                    "property_bag_for_children":{"#crop":"Quince"}}},
                {"cart":{"type":"factory","control_ids":{"row":"cart_tag@nursery.tag"},
                    "property_bag_for_children":{"#crop":"Peach"}}}
            ]}
    })UI",
                       childBagDocument, childBagError));
    auto orchard = ctx.create_document(childBagDocument, "nursery.orchard");
    orchard.set("#source_name", "external");
    orchard.set_factory("drawer", {item("row", "a")});
    orchard.set_factory("pack", {item("ignored_by_clone", "a")});
    orchard.set_factory("cart", {item("row", "a")});
    const auto& garden = orchard.layout(view);
    const auto& bed = find(garden, "bed");
    CHECK(bed.property_bag.Find("#crop")->string == "Pear" && number(bed, "#shade") == 0);
    CHECK(!bed.property_bag.Find("#flag")->boolean && !bed.property_bag.Find("#private_note"));
    const auto* sample = bed.property_bag.Find("#sample");
    const auto* metadata = bed.property_bag.Find("#metadata");
    const auto* literal = bed.property_bag.Find("#literal");
    CHECK(sample && sample->IsArray() && sample->array.size() == 2 && sample->array[1].Integer() == 9);
    CHECK(metadata && metadata->Find("organic") && metadata->Find("organic")->boolean);
    CHECK(literal && literal->string == "#source_name" && number(bed, "#math") == 7);
    const auto& label = find(garden, "label");
    CHECK(label.text == "Apricot" && number(label, "#shade") == 3 &&
          label.property_bag.Find("#flag")->boolean);
    std::vector<std::string> gridTags;
    for (const auto& cell : garden.controls)
        if (cell.id == "tag")
            gridTags.push_back(cell.text);
    CHECK(gridTags == std::vector<std::string>({"Lime", "Lime", "Fig", "Fig"}));
    CHECK(find(garden, "drawer_tag").text == "Plum");
    CHECK(find(garden, "pack_tag").text == "Quince");
    CHECK(find(garden, "cart_tag").text == "Apricot");
    orchard.set("#seasonal_crop", "Cherry");
    CHECK(find(orchard.layout(view), "label").text == "Cherry");

    value requestDocument;
    std::string requestError;
    CHECK(value::Parse(R"({
        "namespace":"station",
        "sign":{"type":"label","size":[34,9],"text":"#notice","localize":false},
        "card":{"type":"panel","$destination|default":"Depot","property_bag":{"#notice":"Card default"},
            "property_bag_for_children":{"#notice":"Inherited default","#platform":4},"controls":[
                {"heading@station.sign":{"property_bag":{"#notice":"Heading default","#destination":"$destination"}}},
                {"details":{"type":"panel","controls":[{"detail@station.sign":{}}]}},
                {"live@station.sign":{"bindings":[{"binding_name":"#now_boarding","binding_name_override":"#notice"}]}},
                {"grid":{"type":"grid","grid_fill_direction":"horizontal","size":[70,12],"grid_item_template":"station.sign"}}
            ]},
        "page":{"type":"screen","controls":[
            {"shelf":{"type":"panel","factory":{"name":"cards","control_ids":{"row":"station.card"}}}},
            {"other@station.sign":{"property_bag":{"#notice":"Outside"}}}
        ]},
        "clone_page":{"type":"screen","controls":[
            {"clone":{"type":"panel","factory":{"name":"clones","control_name":"station.card"}}}
        ]}
    })",
                       requestDocument, requestError));
    auto departures = ctx.create_document(requestDocument, "station.page");
    value changes;
    CHECK(value::Parse("[6,8]", changes, requestError));
    auto train = item("row", "train");
    train.vars = {{"$destination", value("Harbour")}};
    train.properties = {{"#notice", value("Delayed")}, {"#platform", value()}, {"#changes", changes}};
    departures.set("#now_boarding", "Boarding");
    departures.set_factory("cards", {train});
    const auto& board = departures.layout(view);
    CHECK(find(board, "card").property_bag.Find("#notice")->string == "Card default");
    CHECK(find(board, "heading").text == "Delayed" && find(board, "detail").text == "Delayed");
    CHECK(find(board, "live").text == "Boarding" && find(board, "other").text == "Outside");
    const auto& heading = find(board, "heading").property_bag;
    CHECK(heading.Find("#destination")->string == "Harbour");
    const auto* platform = heading.Find("#platform");
    const auto* changeList = heading.Find("#changes");
    CHECK(platform && platform->IsNull() && changeList && changeList->Dump() == "[6,8]");
    const auto fittedSigns = std::ranges::count_if(board.controls, [](const auto& cell) {
        return cell.id == "sign" && cell.text == "Delayed";
    });
    CHECK(fittedSigns == 2);
    const auto firstPath = find(board, "heading").path;
    train.properties.erase("#notice");
    departures.set_factory("cards", {train});
    const auto& updated = departures.layout(view);
    CHECK(find(updated, "heading").text == "Heading default" && find(updated, "heading").path == firstPath);
    CHECK(find(updated, "detail").text == "Inherited default");
    auto clonedDepartures = ctx.create_document(requestDocument, "station.clone_page");
    train.properties.insert_or_assign("#notice", value("Cancelled"));
    clonedDepartures.set_factory("clones", {train});
    CHECK(find(clonedDepartures.layout(view), "detail").text == "Cancelled");

    value gridDocument;
    std::string gridError;
    CHECK(value::Parse(R"({
        "namespace":"samples",
        "tile":{"type":"image","size":[11,7],"texture":"textures/probe"},
        "variable_tile@samples.tile":{"bindings":[{"binding_type":"collection","binding_collection_name":"cells",
            "binding_name":"#cell_size","binding_name_override":"#size"}],"controls":[{"caption":{"type":"label",
            "text":"#label","localize":false,"bindings":[{"binding_type":"view","source_control_name":"pitch_page",
                "source_property_name":"#caption","target_property_name":"#label","resolve_ancestor_scope":true}]}}]},
        "fixed":{"type":"grid","grid_item_template":"samples.tile","size":["default","default"],
            "grid_dimensions":[2,2],"grid_dimension_binding":"#dimensions",
            "bindings":[{"binding_name":"#panel_dimensions","binding_name_override":"#dimensions"}]},
        "empty":{"type":"grid","grid_item_template":"samples.tile"},
        "vertical":{"type":"grid","grid_rescaling_type":"vertical","grid_fill_direction":"horizontal",
            "maximum_grid_items":5,"grid_item_template":"samples.tile","size":["default",17]},
        "horizontal":{"type":"grid","grid_rescaling_type":"horizontal","grid_fill_direction":"vertical",
            "maximum_grid_items":5,"grid_item_template":"samples.tile","size":[24,"default"]},
        "fixed_page":{"type":"screen","controls":[{"grid@samples.fixed":{}}]},
        "empty_page":{"type":"screen","controls":[{"grid@samples.empty":{}}]},
        "vertical_page":{"type":"screen","controls":[{"grid@samples.vertical":{}}]},
        "horizontal_page":{"type":"screen","controls":[{"grid@samples.horizontal":{}}]},
        "float_limit_page":{"type":"screen","controls":[{"grid@samples.horizontal":{"maximum_grid_items":5.0}}]},
        "fit":{"type":"grid","grid_dimensions":[7,4],"grid_fill_direction":"horizontal",
            "grid_item_template":"samples.tile","size":["100%","default"]},
        "fit_page":{"type":"screen","controls":[{"grid@samples.fit":{}}]},
        "column_page":{"type":"screen","controls":[{"grid@samples.fit":{
            "grid_fill_direction":"vertical","size":["default","100%"]}}]},
        "collection_page":{"type":"screen","controls":[{"grid@samples.fit":{
            "collection_name":"cells","grid_fill_direction":"vertical","size":["default","100%"]}}]},
        "pitch_page":{"type":"screen","property_bag":{"#caption":"Sample tile"},"controls":[{"grid@samples.fit":{
            "collection_name":"cells","grid_item_template":"samples.variable_tile"}}]}
    })",
                       gridDocument, gridError));
    auto fixed = ctx.create_document(gridDocument, "samples.fixed_page");
    const auto tiles = [](const frame& frame) {
        std::vector<rect> positions;
        const auto origin = find(frame, "grid").bounds;
        for (const auto& cell : frame.controls) {
            if (cell.id == "tile")
                positions.push_back({cell.bounds.x - origin.x, cell.bounds.y - origin.y, cell.bounds.width,
                                     cell.bounds.height});
        }
        return positions;
    };
    CHECK(tiles(fixed.layout(view)).size() == 4);
    const auto setDimensions = [&](int columns, int rows) {
        auto pair = value::MakeArray();
        pair.array = {value(columns), value(rows)};
        fixed.set("#panel_dimensions", std::move(pair));
    };
    setDimensions(1, 3);
    const auto bound = tiles(fixed.layout(view));
    CHECK(bound.size() == 3 && bound[2].x == 0 && bound[2].y == 14);
    setDimensions(0, 3);
    CHECK(tiles(fixed.layout(view)).empty());
    setDimensions(3, 0);
    CHECK(tiles(fixed.layout(view)).empty());
    setDimensions(3, 1);
    CHECK(tiles(fixed.layout(view)).size() == 3);
    auto empty = ctx.create_document(gridDocument, "samples.empty_page");
    CHECK(tiles(empty.layout(view)).empty());
    auto columnMajor = ctx.create_document(gridDocument, "samples.vertical_page");
    const auto columns = tiles(columnMajor.layout(view));
    CHECK(columns.size() == 5 && columns[1].x == 0 && columns[1].y == 7 && columns[4].x == 22);
    auto rowMajor = ctx.create_document(gridDocument, "samples.horizontal_page");
    const auto rows = tiles(rowMajor.layout(view));
    CHECK(rows.size() == 5 && rows[1].x == 11 && rows[1].y == 0 && rows[4].y == 14);
    auto floatLimit = ctx.create_document(gridDocument, "samples.float_limit_page");
    CHECK(tiles(floatLimit.layout(view)).empty());
    auto fit = ctx.create_document(gridDocument, "samples.fit_page");
    const auto& wide = fit.layout({37, 26});
    const auto fittedRow = tiles(wide);
    CHECK(fittedRow.size() == 3 && fittedRow[2].x == 22 && fittedRow[2].y == 0);
    CHECK(find(wide, "grid").bounds.height == 7);
    const auto originalPaths = paths(wide, "tile");
    const auto& narrow = fit.layout({21, 26});
    CHECK(tiles(narrow).size() == 1 && paths(narrow, "tile").front() == originalPaths.front());
    CHECK(paths(fit.layout({37, 26}), "tile") == originalPaths);
    auto fitColumn = ctx.create_document(gridDocument, "samples.column_page");
    const auto& tall = fitColumn.layout({37, 26});
    const auto fittedColumn = tiles(tall);
    CHECK(fittedColumn.size() == 3 && fittedColumn[2].x == 0 && fittedColumn[2].y == 14);
    CHECK(find(tall, "grid").bounds.width == 11);
    auto fitCollection = ctx.create_document(gridDocument, "samples.collection_page");
    fitCollection.set_collection("cells", std::vector<bindings>(2));
    const auto& limited = fitCollection.layout({37, 26});
    CHECK(tiles(limited).size() == 2 && find(limited, "tile", 1).collection == "cells");
    CHECK(tiles(fitCollection.layout({37, 8})).size() == 1);
    fitCollection.set_collection("cells", {});
    CHECK(tiles(fitCollection.layout({37, 26})).empty());
    auto pitch = ctx.create_document(gridDocument, "samples.pitch_page");
    value wideCell;
    CHECK(value::Parse("[17,7]", wideCell, gridError));
    pitch.set_collection("cells", {{}, {{"#cell_size", wideCell}}, {}});
    const auto& pitchFrame = pitch.layout({37, 26});
    const auto origin = find(pitchFrame, "grid").bounds.x;
    CHECK(find(pitchFrame, "variable_tile", 1).bounds.width == 17);
    CHECK(find(pitchFrame, "variable_tile", 2).bounds.x - origin == 22);
    CHECK(find(pitchFrame, "caption", 2).text == "Sample tile");

    value bindingScopeDocument;
    CHECK(value::Parse(R"JSON({
        "namespace":"dispatch_board",
        "reader":{"type":"panel","$source|default":"producer","$sibling|default":false,
            "$ancestor|default":false,"bindings":[
                {"binding_type":"view","source_control_name":"$source","source_property_name":"#slot",
                    "target_property_name":"#received","resolve_sibling_scope":"$sibling",
                    "resolve_ancestor_scope":"$ancestor"}
            ]},
        "page":{"type":"screen","property_bag":{"#slot":99},"$hidePrimary|default":false,"controls":[
            {"panel":{"type":"panel","controls":[
                {"near":{"type":"panel","controls":[{"producer":{"type":"panel","property_bag":{"#slot":22}}}]}},
                {"later":{"type":"panel","controls":[{"producer":{"type":"panel","property_bag":{"#slot":33}}}]}},
                {"default@dispatch_board.reader":{}},
                {"sibling@dispatch_board.reader":{"$sibling":true}},
                {"parent@dispatch_board.reader":{"$source":"page","$ancestor":true}},
                {"contradictory@dispatch_board.reader":{"$source":"page","$ancestor":true,"$sibling":true}},
                {"computed@dispatch_board.reader":{"$source":"('pro' + 'ducer')","$sibling":"(1 = 0)"}},
                {"implicit_self":{"type":"panel","property_bag":{"#slot":13},"bindings":[
                    {"binding_type":"view","source_property_name":"#slot","target_property_name":"#received",
                        "resolve_sibling_scope":true}
                ]}},
                {"deep":{"type":"panel","controls":[{"nest":{"type":"panel","controls":[
                    {"level":{"type":"panel","property_bag":{"#slot":50}}}
                ]}}]}},
                {"shallow":{"type":"panel","controls":[{"level":{"type":"panel","property_bag":{"#slot":60}}}]}},
                {"depth@dispatch_board.reader":{"$source":"level","$sibling":true}},
                {"page":{"type":"panel","property_bag":{"#slot":111}}}
            ]}},
            {"producer":{"type":"panel","ignored":"$hidePrimary","property_bag":{"#slot":10}}},
            {"producer":{"type":"panel","property_bag":{"#slot":11}}}
        ]},
        "message":{"type":"panel","property_bag":{"#slot":55}},
        "messages":{"type":"screen","controls":[
            {"spawn":{"type":"factory","insert_location":"front","control_name":"dispatch_board.message"}},
            {"receive@dispatch_board.reader":{"$source":"message","$sibling":true}}
        ]}
    })JSON",
                       bindingScopeDocument, gridError));
    auto dispatchBoard = ctx.create_document(bindingScopeDocument, "dispatch_board.page");
    const auto& bindingBoard = dispatchBoard.layout(view);
    CHECK(number(find(bindingBoard, "default"), "#received") == 10);
    CHECK(number(find(bindingBoard, "sibling"), "#received") == 22);
    CHECK(number(find(bindingBoard, "parent"), "#received") == 99);
    CHECK(number(find(bindingBoard, "contradictory"), "#received") == 111);
    CHECK(number(find(bindingBoard, "computed"), "#received") == 10);
    CHECK(number(find(bindingBoard, "implicit_self"), "#received") == 13);
    CHECK(number(find(bindingBoard, "depth"), "#received") == 60);
    dispatchBoard.set_variable("$hidePrimary", value(true));
    CHECK(number(find(dispatchBoard.layout(view), "default"), "#received") == 11);
    auto messages = ctx.create_document(bindingScopeDocument, "dispatch_board.messages");
    messages.set_factory("spawn", {item("created", "first")});
    CHECK(number(find(messages.layout(view), "receive"), "#received") == 55);

    value conditionsDocument;
    CHECK(value::Parse(R"({
        "namespace":"timetable",
        "page":{"type":"screen","controls":[
            {"source":{"type":"panel","bindings":[
                {"binding_name":"#feed","binding_name_override":"#reading"}
            ]}},
            {"reader":{"type":"panel","visible":"#show","property_bag":{"#captured":-1,"#edge":-2},"bindings":[
                {"binding_type":"view","source_control_name":"source","source_property_name":"#reading",
                    "target_property_name":"#subscription","binding_condition":"once"},
                {"binding_name":"#late","binding_name_override":"#captured","binding_condition":"once"},
                {"binding_name":"#feed","binding_name_override":"#edge","binding_condition":"visibility_changed"}
            ]}},
            {"mirror":{"type":"panel","bindings":[
                {"binding_type":"view","source_control_name":"reader","source_property_name":"#subscription",
                    "target_property_name":"#reading","binding_condition":"always_when_visible"},
                {"binding_type":"view","source_control_name":"reader","source_property_name":"#captured",
                    "target_property_name":"#captured"},
                {"binding_type":"view","source_control_name":"reader","source_property_name":"#edge",
                    "target_property_name":"#edge"}
            ]}},
            {"row":{"type":"panel","collection_name":"arrivals","property_bag":{"#capture":-3},"bindings":[
                {"binding_type":"collection","binding_collection_name":"arrivals","binding_name":"#delay",
                    "binding_name_override":"#capture","binding_condition":"once"}
            ]}},
            {"late_caption":{"type":"label","text":"#late","bindings":[
                {"binding_name":"#late","binding_condition":"once"}
            ]}}
        ]}
    })",
                       conditionsDocument, gridError));
    auto timetable = ctx.create_document(conditionsDocument, "timetable.page");
    const auto mirror = [&](const char* name) {
        return number(find(timetable.layout(view), "mirror"), name);
    };
    timetable.set("#feed", value(10));
    CHECK(mirror("#reading") == 10 && mirror("#captured") == -1 && mirror("#edge") == -2);
    CHECK(paths(timetable.layout(view), "reader").empty());
    timetable.set("#late", value(100));
    timetable.set("#feed", value(20));
    timetable.set("#show", value(true));
    CHECK(mirror("#reading") == 20 && mirror("#captured") == -1 && mirror("#edge") == 20);
    CHECK(find(timetable.layout(view), "late_caption").text.empty());
    timetable.set("#feed", value(30));
    CHECK(mirror("#reading") == 30 && mirror("#edge") == 20);
    timetable.set("#show", value(false));
    timetable.set("#feed", value(40));
    CHECK(mirror("#reading") == 40 && mirror("#edge") == 40);
    timetable.set("#feed", value(50));
    CHECK(mirror("#reading") == 50 && mirror("#edge") == 40);

    timetable.set_collection_rows("arrivals", {{"first", {}}});
    CHECK(number(find(timetable.layout(view), "row"), "#capture") == -3);
    timetable.set_collection_rows("arrivals", {{"first", {{"#delay", value(7)}}}});
    CHECK(number(find(timetable.layout(view), "row"), "#capture") == -3);
    timetable.set_collection_rows("arrivals", {{"second", {{"#delay", value(11)}}}});
    CHECK(number(find(timetable.layout(view), "row"), "#capture") == 11);

    value profileDocument;
    CHECK(value::Parse(R"({
        "namespace":"seed_catalog",
        "sheet":{"type":"label","text":"Seed list","size":[30,12]},
        "card":{"type":"label","text":"Seed card","size":[20,18]},
        "catalog":{"type":"grid","grid_dimensions":[1,1],"grid_item_template":"$entry_template",
            "$desktop_screen|default":false,
            "variables":[
                {"requires":"$desktop_screen","$entry_template":"seed_catalog.sheet"},
                {"requires":"$pocket_screen","$entry_template":"seed_catalog.card"}]},
        "page":{"type":"screen","controls":[
            {"catalog@catalog":{}},
            {"samples":{"type":"factory","control_ids":{"insert":"sample@seed_catalog.catalog"}}}
        ]}
    })",
                       profileDocument, gridError));
    auto seedCatalog = ctx.create_document(profileDocument, "seed_catalog.page");
    seedCatalog.set_factory("samples", {item("insert", "seed-sample")});
    const auto& classic = seedCatalog.layout(view);
    CHECK(paths(classic, "sheet").size() == 2 && paths(classic, "card").empty());
    CHECK(find(classic, "sheet").text == "Seed list" && seedCatalog.report().invalidControls.empty());
    const auto classicCompilations = seedCatalog.compilation_count();
    seedCatalog.set_ui_profile(ui_profile::pocket);
    const auto& pocket = seedCatalog.layout(view);
    CHECK(paths(pocket, "card").size() == 2 && paths(pocket, "sheet").empty());
    CHECK(find(pocket, "card").text == "Seed card" && seedCatalog.report().invalidControls.empty());
    CHECK(seedCatalog.compilation_count() == classicCompilations + 1);
    seedCatalog.set_ui_profile(ui_profile::pocket);
    seedCatalog.layout(view);
    CHECK(seedCatalog.compilation_count() == classicCompilations + 1);
    seedCatalog.set_ui_profile(ui_profile::classic);
    CHECK(paths(seedCatalog.layout(view), "sheet").size() == 2);

    value editionDocument;
    CHECK(value::Parse(R"JSON({
        "namespace":"studio_noticeboard",
        "page":{"type":"screen","controls":[
            {"capabilities":{"type":"panel","property_bag":{
                "#available":["$win10_edition","$is_xboxlive_enabled","$supports_add_friend",
                    "$is_publish","$test_infrastructure_disabled","$new_video_settings",
                    "$is_improve_input_response_platform_supported","$is_dynamic_textures_platform_supported"],
                "#unavailable":["$education_edition","$console_edition","$osx_edition","$pocket_edition",
                    "$build_platform_UWP","$apple_os","$google_os","$nx_os","$is_android","$is_chromebook",
                    "$is_ios","$is_ps4","$is_ps5","$is_win10_arm","$is_windows_10_mobile","$thirdpartyconsole",
                    "$xbox_one","$hide_xbox_live_icon","$device_must_be_removed_for_xbl_signin",
                    "$supports_hand_controllers","$fire_tv","$gear_vr","$is_holographic","$is_living_room_mode",
                    "$is_mobile_vr","$is_reality_mode","$is_settopbox","$oculus_rift","$psvr","$pre_release",
                    "$beta_build","$creator_build","$built_with_ore_ui_docs_and_tests"]
            }}},
            {"group_booking":{"type":"panel","ignored":"(not $education_edition)","controls":[
                {"booking_title":{"type":"label","text":"Book a group visit"}}
            ]
}
},
            {"studio_hours":{"type":"label","text":"Studio hours",
                "ignored":"(not ($is_publish and (not $pre_release)))"}}
        ]
}
    })JSON",
                       editionDocument, gridError));
    auto noticeboard = ctx.create_document(editionDocument, "studio_noticeboard.page");
    const auto checkFlags = [&](const frame& scene) {
        const auto& flags = find(scene, "capabilities").property_bag;
        const auto* available = flags.Find("#available");
        const auto* unavailable = flags.Find("#unavailable");
        return available && available->IsArray() && available->array.size() == 8 &&
               std::ranges::all_of(available->array,
                                   [](const auto& flag) {
                                       return flag.IsBool() && flag.boolean;
                                   }) &&
               unavailable && unavailable->IsArray() && unavailable->array.size() == 33 &&
               std::ranges::all_of(unavailable->array, [](const auto& flag) {
                   return flag.IsBool() && !flag.boolean;
               });
    };
    CHECK(checkFlags(noticeboard.layout(view)));
    CHECK(paths(noticeboard.layout(view), "booking_title").empty());
    CHECK(find(noticeboard.layout(view), "studio_hours").text == "Studio hours");
    CHECK(noticeboard.report().unresolvedVariables.empty());
    noticeboard.set_ui_profile(ui_profile::pocket);
    CHECK(checkFlags(noticeboard.layout(view)));
    noticeboard.set_variable("$education_edition", value(true));
    CHECK(find(noticeboard.layout(view), "booking_title").text == "Book a group visit");
    CHECK(noticeboard.unset_variable("$education_edition"));
    CHECK(paths(noticeboard.layout(view), "booking_title").empty());

    value inputModeDocument;
    CHECK(value::Parse(R"JSON({
        "namespace":"trail_map",
        "prompt":{"type":"label","text":"$instructions","$instructions|default":"Choose an input device",
            "property_bag":{"#modes":["$mouse","$touch","$game_pad","$gamepad_and_mouse"]},
            "variables":[
                {"requires":"$mouse","$instructions":"Click a marker"},
                {"requires":"$touch","$instructions":"Tap a marker"},
                {"requires":"$game_pad","$instructions":"Select a marker"},
                {"requires":"$gamepad_and_mouse","$instructions":"Point at a marker"}]},
        "page":{"type":"screen","controls":[
            {"instructions@prompt":{}},
            {"legend":{"type":"factory","control_ids":{"show":"legend_tip@trail_map.prompt"}}},
            {"tap_target":{"type":"button","ignored":"(not $touch)"}}
        ]}
    })JSON",
                       inputModeDocument, gridError));
    auto trailMap = ctx.create_document(inputModeDocument, "trail_map.page");
    trailMap.set_factory("legend", {item("show", "trail-legend")});
    const auto& initialMap = trailMap.layout(view);
    CHECK(find(initialMap, "instructions").text == "Click a marker");
    const auto legendPath = find(initialMap, "legend_tip").path;
    const std::pair<input_mode, std::string_view> samples[] = {
        {input_mode::touch, "Tap a marker"},
        {input_mode::gamepad, "Select a marker"},
        {input_mode::gamepad_and_mouse, "Point at a marker"},
        {input_mode::motion_controller, "Choose an input device"},
        {input_mode::none, "Choose an input device"},
        {input_mode::keyboard_mouse, "Click a marker"},
    };
    for (const auto& [mode, instructions] : samples) {
        const auto compilation = trailMap.compilation_count();
        CHECK(trailMap.set_input_mode(mode));
        CHECK(!trailMap.set_input_mode(mode));
        const auto& map = trailMap.layout(view);
        CHECK(find(map, "instructions").text == instructions);
        CHECK(find(map, "legend_tip").path == legendPath && find(map, "legend_tip").text == instructions);
        CHECK(paths(map, "tap_target").empty() == (mode != input_mode::touch));
        const auto* flags = find(map, "instructions").property_bag.Find("#modes");
        CHECK(flags && flags->IsArray() && flags->array.size() == 4);
        CHECK(std::ranges::all_of(flags->array, [](const auto& flag) {
            return flag.IsBool();
        }));
        CHECK(std::ranges::count_if(flags->array, [](const auto& flag) {
                  return flag.boolean;
              }) == (mode == input_mode::none || mode == input_mode::motion_controller ? 0 : 1));
        CHECK(trailMap.compilation_count() == compilation + 1);
        CHECK(trailMap.report().unresolvedVariables.empty());
    }

    value references;
    CHECK(value::Parse(R"JSON({
        "namespace":"observatory",
        "exposure":{"type":"label","text":"#caption","bindings":[
            {"binding_type":"collection","binding_collection_name":"exposures",
             "binding_name":"('#exposure_' + $slot)","binding_name_override":"#caption"}
        ]},
        "page":{"type":"screen","controls":[
            {"catalog":{"type":"panel","property_bag":{"#name_1":"Polaris","#name_2":"Vega"}}},
            {"camera":{"type":"label","text":"#caption","property_bag":{"#name_1":"Local name"},"bindings":[
                {"binding_type":"view","source_control_name":"catalog",
                 "source_property_name":"('#name_' + $slot)","target_property_name":"#caption"}
            ]}},
            {"literal":{"type":"label","text":"#caption","property_bag":{"#name_1":"Local name"},"bindings":[
                {"binding_type":"view","source_control_name":"catalog",
                 "source_property_name":"('#name_1')","target_property_name":"#caption"}
            ]}},
            {"dome":{"type":"label","text":"#condition","bindings":[
                {"binding_name":"('#dome_' + $slot + '_status')","binding_name_override":"#condition"}
            ]}},
            {"exposures":{"type":"grid","grid_dimensions":[1,1],"collection_name":"exposures",
                          "grid_item_template":"observatory.exposure"}}
        ]}
    })JSON",
                       references, gridError));
    auto observations = ctx.create_document(references, "observatory.page", {{"$slot", value(1)}});
    observations.set("#dome_1_status", value("Open"));
    observations.set("#dome_2_status", value("Closed"));
    observations.set("#exposure_1", value("Global exposure"));
    observations.set_collection("exposures",
                                {{{"#exposure_1", value("Long")}, {"#exposure_2", value("Short")}}});
    const auto& firstStar = observations.layout(view);
    CHECK(find(firstStar, "camera").text == "Polaris");
    CHECK(find(firstStar, "literal").text == "#name_1");
    CHECK(find(firstStar, "dome").text == "Open");
    CHECK(find(firstStar, "exposure").text == "Long");
    observations.set_variable("$slot", value(2));
    const auto& secondStar = observations.layout(view);
    CHECK(find(secondStar, "camera").text == "Vega");
    CHECK(find(secondStar, "dome").text == "Closed");
    CHECK(find(secondStar, "exposure").text == "Short");
    observations.set_variable("$slot", value(3));
    const auto& missingStar = observations.layout(view);
    CHECK(find(missingStar, "camera").text.empty());
    CHECK(find(missingStar, "dome").text.empty());

    std::cout
        << "Persistent defaults, missing bindings, hidden descendants, keyed rows, isolated factory "
           "state, grid rescaling, view binding scopes, binding conditions and animation endpoints passed\n";
}
