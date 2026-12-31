#include "jsonui/detail/JsonUi.hpp"
#include "jsonui/detail/UiExpr.hpp"

#include <algorithm>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace jsonui::engine {
namespace {
constexpr std::size_t kNone = static_cast<std::size_t>(-1);

struct Branches {
    struct Entry {
        Node* node;
        std::size_t parent, end; // the branch is [own index, end)
        bool open = false;       // something outside depends on this branch
    };

    struct Lookup {
        std::size_t from, scope; // `scope` is the branch that the search covers
    };

    std::vector<Entry> entries;
    std::unordered_map<std::string_view, std::vector<std::size_t>> named;
    std::unordered_map<std::string, std::vector<Lookup>> lookups;
    std::vector<std::size_t> unknown;    // search for a name that is only known while the screen runs
    std::vector<std::size_t> uncompiled; // factories whose templates are compiled when they are needed

    static bool Fixed(const std::string& text) {
        return !IsExpression(text) && text.find_first_of("$#") == std::string::npos;
    }

    static std::string Trimmed(const std::string& name) {
        const auto first = name.find_first_not_of(" ('\"\t"), last = name.find_last_not_of(" )'\"\t");
        return first == std::string::npos ? std::string() : name.substr(first, last - first + 1);
    }

    void AddLookups(const Node& node, std::size_t from, bool own) {
        for (const auto& binding : node.bindings) {
            const auto* source = binding.Find("source_control_name");
            if (!source || !source->IsString() || source->StringOrEmpty().empty())
                continue;
            if (!Fixed(source->StringOrEmpty())) {
                unknown.push_back(from);
                continue;
            }
            const auto set = [&](const char* flag) {
                const auto* value = binding.Find(flag);
                return value && value->IsBool() && value->BoolOr(false);
            };
            // An ancestor stays in the tree, whatever its branches do.
            if (set("resolve_ancestor_scope") && !set("resolve_sibling_scope"))
                continue;
            const auto parent = entries[from].parent;
            const bool sibling = own && set("resolve_sibling_scope") && parent != kNone;
            lookups[Trimmed(source->StringOrEmpty())].push_back({from, sibling ? parent : 0});
        }
    }

    // The controls of a template appear where its factory is.
    void AddTemplate(const Node& node, std::size_t at) {
        if (auto& places = named[node.name]; places.empty() || places.back() != at)
            places.push_back(at);
        AddLookups(node, at, false);
        for (const auto& child : node.children)
            AddTemplate(*child, at);
        if (node.gridTemplate)
            AddTemplate(*node.gridTemplate, at);
        AddFactory(node, at);
    }

    // Templates that are compiled later, like the popups of every container, search in themselves.
    void AddFactory(const Node& node, std::size_t at) {
        for (const auto& control : node.factoryControls)
            if (control.second)
                AddTemplate(*control.second, at);
            else if (uncompiled.empty() || uncompiled.back() != at)
                uncompiled.push_back(at);
    }

    static bool NumbersItself(const Node& node) {
        const auto* group = node.type == "toggle" ? node.props.Find("radio_toggle_group") : nullptr;
        return group && !(group->IsBool() && !group->BoolOr(false));
    }

    void Add(Node& node, std::size_t parent) {
        const auto index = entries.size();
        entries.push_back({&node, parent, 0});
        named[node.name].push_back(index);
        AddLookups(node, index, true);
        AddFactory(node, index);
        for (const auto& child : node.children)
            Add(*child, index);
        if (node.gridTemplate)
            Add(*node.gridTemplate, index);
        entries[index].end = entries.size();
        // Radio toggles count the ones before them.
        if (NumbersItself(node))
            for (auto at = index; at != kNone; at = entries[at].parent)
                entries[at].open = true;
        // A factory can fill its parent, which may show while the factory does not.
        entries[index].open |= !node.factoryControls.empty();
    }

    bool Holds(std::size_t branch, std::size_t index) const {
        return branch <= index && index < entries[branch].end;
    }

    // Every branch that holds `target` but not the searching control is needed by it.
    void Open(std::size_t target, std::size_t from) {
        for (auto at = target; at != kNone && !Holds(at, from); at = entries[at].parent)
            entries[at].open = true;
    }
};
}

std::size_t MarkHiddenBranches(Node& root, std::vector<std::string>* unclear) {
    Branches tree;
    tree.Add(root, kNone);
    if (unclear)
        for (const auto index : tree.unknown)
            unclear->push_back(tree.entries[index].node->path);
    for (const auto& [name, searches] : tree.lookups) {
        const auto found = tree.named.find(name);
        // A name that is nowhere may come from a template.
        const auto& targets = found == tree.named.end() ? tree.uncompiled : found->second;
        // Searches of the whole tree need the branches that do not hold all of them.
        std::size_t first = kNone, last = 0;
        for (const auto& search : searches) {
            if (search.scope == 0) {
                first = std::min(first, search.from);
                last = std::max(last, search.from);
                continue;
            }
            const auto end = tree.entries[search.scope].end;
            for (auto it = std::ranges::lower_bound(targets, search.scope); it != targets.end() && *it < end;
                 ++it)
                tree.Open(*it, search.from);
        }
        if (first != kNone)
            for (const auto target : targets) {
                tree.Open(target, first);
                tree.Open(target, last);
            }
    }
    const auto [firstUnknown, lastUnknown] =
        tree.unknown.empty()
            ? std::pair(kNone, kNone)
            : std::pair(*std::ranges::min_element(tree.unknown), *std::ranges::max_element(tree.unknown));
    std::size_t marked = 0;
    // Who uses the tree may read its root.
    for (std::size_t i = 1; i < tree.entries.size(); ++i) {
        const auto& entry = tree.entries[i];
        entry.node->deferHidden =
            !entry.open && entry.end - i > 1 &&
            (firstUnknown == kNone || (tree.Holds(i, firstUnknown) && tree.Holds(i, lastUnknown)));
        marked += entry.node->deferHidden;
    }
    return marked;
}
}
