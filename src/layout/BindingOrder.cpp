#include "jsonui/detail/layout/BindingOrder.hpp"
#include "jsonui/detail/JsonUi.hpp"

#include <algorithm>
#include <functional>
#include <queue>
#include <unordered_map>
#include <unordered_set>

namespace jsonui::engine::layout {
namespace {
using Edges = std::vector<std::vector<std::size_t>>;
constexpr auto ambiguous = static_cast<std::size_t>(-1);

std::string Property(const json::Value& binding, const char* key) {
    const auto* value = binding.Find(key);
    return value ? value->StringOr("") : "";
}

std::string SourceName(const json::Value& binding) {
    const auto name = Property(binding, "source_control_name");
    const auto first = name.find_first_not_of(" ('\"\t");
    if (first == std::string::npos)
        return {};
    const auto last = name.find_last_not_of(" )'\"\t");
    return name.substr(first, last - first + 1);
}

bool Flag(const json::Value& binding, const char* key) {
    const auto* value = binding.Find(key);
    return value && (value->BoolOr(false) || value->NumberOr(0) != 0);
}

bool IsView(const json::Value& binding) {
    return Property(binding, "binding_type") == "view";
}

bool Gated(const json::Value& binding) {
    const auto condition = Property(binding, "binding_condition");
    return condition == "visible" || condition == "always_when_visible" || condition == "visibility_changed";
}

std::vector<std::size_t> Sort(const Edges& dependencies) {
    const auto count = dependencies.size();
    std::vector<std::size_t> remaining(count);
    Edges dependents(count);
    bool any = false;
    for (std::size_t i = 0; i < count; ++i) {
        remaining[i] = dependencies[i].size();
        any |= remaining[i] != 0;
        for (const auto source : dependencies[i])
            dependents[source].push_back(i);
    }
    if (!any)
        return {};
    std::priority_queue<std::size_t, std::vector<std::size_t>, std::greater<>> ready;
    for (std::size_t i = 0; i < count; ++i)
        if (!remaining[i])
            ready.push(i);
    std::vector<std::size_t> result;
    result.reserve(count);
    while (!ready.empty()) {
        const auto i = ready.top();
        ready.pop();
        result.push_back(i);
        for (const auto dependent : dependents[i])
            if (!--remaining[dependent])
                ready.push(dependent);
    }
    for (std::size_t i = 0; i < count; ++i)
        if (remaining[i])
            result.push_back(i);
    return result;
}

void Add(Edges& edges, std::size_t target, std::size_t source) {
    if (target != source && std::ranges::find(edges[target], source) == edges[target].end())
        edges[target].push_back(source);
}

void Index(std::unordered_map<std::string, std::size_t>& index, const std::string& name, std::size_t i) {
    const auto [it, inserted] = index.try_emplace(name, i);
    if (!inserted && it->second != i)
        it->second = ambiguous;
}

struct Branch {
    std::unordered_set<std::string> names;
    std::unordered_set<std::string> references;
};

void Collect(const Node& node, Branch& branch, bool root) {
    branch.names.insert(node.name);
    for (const auto& binding : node.bindings) {
        if (!IsView(binding) || Flag(binding, "resolve_ancestor_scope") ||
            (!root && Flag(binding, "resolve_sibling_scope")))
            continue;
        const auto source = SourceName(binding);
        if (!source.empty() && source != node.name)
            branch.references.insert(source);
    }
    for (const auto& child : node.children)
        Collect(*child, branch, false);
}
}

std::vector<std::size_t> ChildBindingOrder(const Node& node) {
    const auto count = node.children.size();
    if (count < 2)
        return {};
    std::vector<Branch> branches(count);
    std::unordered_map<std::string, std::size_t> direct, nested;
    bool hasReferences = false;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& child = *node.children[i];
        Index(direct, child.name, i);
        Collect(child, branches[i], true);
        hasReferences |= !branches[i].references.empty();
        for (const auto& name : branches[i].names)
            Index(nested, name, i);
    }
    if (!hasReferences)
        return {};
    Edges edges(count);
    for (std::size_t i = 0; i < count; ++i) {
        for (const auto& name : branches[i].references) {
            if (branches[i].names.contains(name))
                continue;
            auto source = ambiguous;
            if (const auto it = direct.find(name); it != direct.end())
                source = it->second;
            else if (const auto it = nested.find(name); it != nested.end())
                source = it->second;
            if (source != ambiguous)
                Add(edges, i, source);
        }
    }
    return Sort(edges);
}

std::vector<std::size_t> PropertyBindingOrder(const Node& node) {
    const auto count = node.bindings.size();
    if (count < 2)
        return {};
    std::unordered_map<std::string, std::size_t> producers;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& binding = node.bindings[i];
        const auto type = Property(binding, "binding_type");
        if (type == "none" || type == "collection_details")
            continue;
        auto target = IsView(binding) ? Property(binding, "target_property_name")
                                      : Property(binding, "binding_name_override");
        if (target.empty() && !IsView(binding))
            target = Property(binding, "binding_name");
        if (target.starts_with('#') && target.find_first_of(" ()\t") == std::string::npos)
            Index(producers, target, i);
    }
    Edges edges(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto& binding = node.bindings[i];
        if (!IsView(binding))
            continue;
        const auto source = SourceName(binding);
        if (!source.empty() && source != node.name)
            continue;
        const auto it = producers.find(Property(binding, "source_property_name"));
        if (it == producers.end() || it->second == ambiguous || it->second == i ||
            Gated(node.bindings[it->second]) != Gated(binding))
            continue;
        Add(edges, i, it->second);
    }
    return Sort(edges);
}
}
