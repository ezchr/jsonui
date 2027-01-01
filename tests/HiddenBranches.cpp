#include <jsonui/detail/JsonUi.hpp>
#include <jsonui/detail/UiLayout.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace jsonui::engine;
namespace json = jsonui::json;

#define CHECK(condition)                                                                                     \
    do {                                                                                                     \
        if (!(condition)) {                                                                                  \
            std::cerr << "line " << __LINE__ << ": " #condition "\n";                                        \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

namespace {
struct Pages final : UiData {
    int page = 0;
    bool Global(const std::string& name, json::Value& out) const override {
        if (name != "#first" && name != "#second")
            return false;
        out = json::Value((name == "#first") == (page == 0));
        return true;
    }
    int CollectionSize(const std::string&) const override {
        return 0;
    }
    bool CollectionValue(const std::string&, int, const std::string&, json::Value&) const override {
        return false;
    }
    std::vector<FactoryItem> Factory(const std::string&) const override {
        return {};
    }
};

const LNode* Find(const LNode& node, std::string_view id) {
    if (node.id == id)
        return &node;
    for (const auto& kid : node.kids)
        if (const auto* found = Find(*kid, id))
            return found;
    return nullptr;
}

const Node* FindSource(const Node& node, std::string_view name) {
    if (node.name == name)
        return &node;
    for (const auto& child : node.children)
        if (const auto* found = FindSource(*child, name))
            return found;
    return nullptr;
}
}

int main() {
    const auto folder = std::filesystem::temp_directory_path() / "jsonui-hidden-branches";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    std::ofstream(folder / "menu.json") << R"UI({
        "namespace":"menu",
        "page":{"type":"panel","size":[40,20],"controls":[
            {"tile":{"type":"image","size":[8,8],"texture":"textures/a"}},
            {"same":{"type":"panel","size":[4,4],"bindings":[{"binding_type":"view","source_control_name":"tile",
                "resolve_sibling_scope":true,"source_property_name":"#x","target_property_name":"#y"}]}}]},
        "screen":{"type":"panel","size":["100%","100%"],"controls":[
            {"first@menu.page":{"bindings":[{"binding_name":"#first","binding_name_override":"#visible"}]}},
            {"second@menu.page":{"bindings":[{"binding_name":"#second","binding_name_override":"#visible"}]}},
            {"source":{"type":"panel","bindings":[{"binding_name":"#second","binding_name_override":"#visible"}],
                "controls":[{"told":{"type":"panel","size":[1,1],"property_bag":{"#word":"yes"}}}]}},
            {"asking":{"type":"label","text":"#text","size":[30,10],"bindings":[{"binding_type":"view",
                "source_control_name":"told","source_property_name":"#word","target_property_name":"#text"}]}},
            {"radio":{"type":"panel","bindings":[{"binding_name":"#second","binding_name_override":"#visible"}],
                "controls":[{"pick":{"type":"toggle","size":[2,2],"radio_toggle_group":true,"toggle_name":"tabs"}}]}}
        ]}
    })UI";
    UiLibrary library;
    library.SetRoots({folder.string()});
    CHECK(library.Scan());
    BuildReport report;
    auto tree = BuildTree(library, "menu.screen", {}, report);
    CHECK(tree);
    CHECK(MarkHiddenBranches(*tree) == 2);
    CHECK(FindSource(*tree, "first")->deferHidden && FindSource(*tree, "second")->deferHidden);
    CHECK(!FindSource(*tree, "source")->deferHidden); // `asking` reads a control in it
    CHECK(!FindSource(*tree, "radio")->deferHidden);  // the toggle counts the ones before it

    Pages data;
    AnimHost host;
    UiServices services;
    services.anim = &host;
    EvaluationCache cache;
    const auto show = [&](int page) {
        data.page = page;
        return EvaluateTree(*tree, data, services, cache, 200, 100);
    };
    const auto* root = show(0);
    CHECK(root);
    CHECK(Find(*root, "first")->visible && Find(*root, "first")->kids.size() == 2);
    CHECK(!Find(*root, "second")->visible && Find(*root, "second")->kids.empty());
    CHECK(Find(*root, "source")->kids.size() == 1);
    CHECK(Find(*root, "asking")->text == "yes");
    root = show(1);
    CHECK(Find(*root, "second")->visible && Find(*root, "second")->kids.size() == 2);
    CHECK(Find(*root, "second")->kids[0]->w == 8);
    CHECK(!Find(*root, "first")->visible && Find(*root, "first")->kids.size() == 2); // it showed before
    root = show(0);
    CHECK(Find(*root, "first")->visible && Find(*root, "first")->kids.size() == 2);
    host.Reopen();
    cache.Reset();
    root = show(0);
    CHECK(Find(*root, "second")->kids.empty());
    std::filesystem::remove_all(folder);
}
