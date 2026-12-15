#include "jsonui/detail/layout/BindingOrder.hpp"
#include "jsonui/detail/JsonUi.hpp"
#include "jsonui/detail/UiExpr.hpp"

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
    auto name = Property(binding, "source_control_name");
    if (IsExpression(name) && name.find_first_of("#$") == std::string::npos) {
        json::Value resolved;
        if (EvalExpression(name, {}, resolved))
            name = resolved.StringOr("");
    }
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
    if (IsView(binding) || Property(binding, "binding_type") == "collection_details")
        return false;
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

void CollectReferences(const Node& node, std::unordered_set<std::string>& references, bool branchRoot) {
    for (const auto& binding : node.bindings) {
        const bool sibling = Flag(binding, "resolve_sibling_scope");
        if (!IsView(binding) || (sibling ? !branchRoot : Flag(binding, "resolve_ancestor_scope")))
            continue;
        const auto source = SourceName(binding);
        if (!source.empty())
            references.insert(source);
    }
    for (const auto& child : node.children)
        CollectReferences(*child, references, false);
}
}

std::vector<std::size_t> ChildBindingOrder(const Node& node) {
    const auto count = node.children.size();
    if (count < 2)
        return {};
    std::vector<std::unordered_set<std::string>> references(count);
    bool hasReferences = false;
    for (std::size_t i = 0; i < count; ++i) {
        CollectReferences(*node.children[i], references[i], true);
        hasReferences |= !references[i].empty();
    }
    if (!hasReferences)
        return {};

    struct Sources {
        std::vector<std::size_t> branches;
        bool certain = false;
    };

    struct Candidate {
        const Node* node;
        std::size_t branch;
        bool canBeIgnored;
    };

    std::unordered_map<std::string, Sources> sources;
    sources[node.name].certain = true;
    std::vector<Candidate> queue;
    for (std::size_t i = 0; i < count; ++i)
        queue.push_back({node.children[i].get(), i, false});
    for (std::size_t i = 0; i < queue.size(); ++i) {
        const auto [candidate, branch, ancestorCanBeIgnored] = queue[i];
        const bool canBeIgnored = ancestorCanBeIgnored || candidate->props.Find("ignored");
        auto& possible = sources[candidate->name];
        if (!possible.certain) {
            possible.branches.push_back(branch);
            possible.certain = !canBeIgnored;
        }
        for (const auto& child : candidate->children)
            queue.push_back({child.get(), branch, canBeIgnored});
    }
    Edges edges(count);
    for (std::size_t i = 0; i < count; ++i)
        for (const auto& name : references[i])
            if (const auto source = sources.find(name); source != sources.end())
                for (const auto branch : source->second.branches)
                    Add(edges, i, branch);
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
