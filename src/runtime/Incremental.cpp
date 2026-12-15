// Incremental evaluation: every control remembers the host reads that shaped it. The next
// evaluation asks the host the same questions; where every answer (and every input from the
// parent) is unchanged, the previous control and its whole subtree move into the new tree instead
// of being rebuilt.
#include "jsonui/detail/layout/Evaluator.hpp"

#include <algorithm>
#include <iterator>

namespace jsonui::engine::layout {
namespace {

bool SameItems(const std::vector<FactoryItem>& a, const std::vector<FactoryItem>& b) {
    return std::ranges::equal(a, b, [](const FactoryItem& x, const FactoryItem& y) {
        return x.id == y.id && x.collection == y.collection && x.index == y.index &&
               x.identity == y.identity && x.age == y.age && x.vars == y.vars && x.properties == y.properties &&
               x.name == y.name;
    });
}

bool SameVars(const Vars* now, const std::optional<Vars>& then) {
    return now ? then && *now == *then : !then;
}

// Placement results of the previous frame; Place and the fit passes compute them again. Measured
// sizes are kept: Measure returns them unchanged when called with the same inputs, so an unchanged
// subtree is not measured again either.
void ResetLayout(LNode& n) {
    n.visible = n.memo->visible;
    n.paint = n.memo->paint;
    n.x = n.y = n.ax = n.ay = 0;
    n.scrollTrackTop = n.scrollTrackHeight = n.scrollMax = 0;
    n.scrollTrackX = n.scrollTrackWidth = 0;
    n.scrollOffset = n.scrollRange = 0;
    n.scrollGesture = n.scrollGestureMotion = n.touchScrollbar = false;
    n.scrollViewportLength = 0;
    n.scrollContent = n.scrollHorizontal = false;
    n.sliderStart = n.sliderEnd = 0;
    n.sliderThumb = {};
    n.sliderVertical = false;
    n.sliderProgressRatio.reset();
    n.lines.clear();
}

} // namespace

void Evaluator::Record(EvalRead read) const {
    if (memoize && recording && recording->memo)
        recording->memo->reads.push_back(std::move(read));
}

void Evaluator::Volatile() const {
    if (memoize && recording && recording->memo)
        recording->memo->reusable = false;
}

void Evaluator::SiblingView() const {
    if (memoize && recording && recording->memo)
        recording->memo->siblingView = true;
}

bool Evaluator::CollectionValue(const std::string& collection, int index, const std::string& binding,
                                json::Value& out) const {
    const bool found = data.CollectionValue(collection, index, binding, out);
    if (memoize)
        Record({.kind = EvalRead::Kind::CollectionValue,
                .found = found,
                .index = index,
                .a = collection,
                .b = binding,
                .value = found ? out : json::Value()});
    return found;
}

std::vector<FactoryItem> Evaluator::Factory(const std::string& name) const {
    std::vector<FactoryItem> items;
    if (services.cacheHostReads) {
        if (const auto it = factories.find(name); it != factories.end())
            items = it->second;
        else {
            items = data.Factory(name);
            if (factories.size() < 64)
                factories.emplace(name, items);
        }
    } else
        items = data.Factory(name);
    if (memoize)
        Record({.kind = EvalRead::Kind::Factory, .a = name, .items = items});
    return items;
}

bool Evaluator::SameFactory(const std::string& name, const std::vector<FactoryItem>& previous) const {
    if (!services.cacheHostReads)
        return SameItems(data.Factory(name), previous);
    if (const auto it = factories.find(name); it != factories.end())
        return SameItems(it->second, previous);
    auto items = data.Factory(name);
    const bool same = SameItems(items, previous);
    if (factories.size() < 64)
        factories.emplace(name, std::move(items));
    return same;
}

bool Evaluator::Requery(const EvalRead& read) const {
    using Kind = EvalRead::Kind;
    switch (read.kind) {
    case Kind::Global: {
        json::Value value;
        const bool found = ReadGlobal(read.a, value);
        return found == read.found && (!found || value == read.value);
    }
    case Kind::CollectionValue: {
        json::Value value;
        const bool found = data.CollectionValue(read.a, read.index, read.b, value);
        return found == read.found && (!found || value == read.value);
    }
    case Kind::CollectionSize:
        return ReadCollectionSize(read.a) == read.index;
    case Kind::CollectionIdentity:
        return data.CollectionIdentity(read.a, read.index) == read.b;
    case Kind::Factory:
        return SameFactory(read.a, read.items);
    case Kind::State:
        return SameVars(services.controlProperties ? services.controlProperties(read.a) : nullptr, read.vars);
    case Kind::Override:
        return SameVars(services.controlOverrides ? services.controlOverrides(read.a) : nullptr, read.vars);
    case Kind::Alpha:
        return (services.alphaOverride ? services.alphaOverride(read.a, read.b) : std::nullopt) ==
               read.number;
    case Kind::Destroyed:
        return (services.anim && services.anim->destroyed.contains(read.a)) == read.found;
    case Kind::Radio: {
        const auto* selection = services.radioSelection;
        const auto it = selection ? selection->find(read.a) : decltype(selection->end()){};
        const bool found = selection && it != selection->end();
        return found == read.found && (!found || it->second == read.index);
    }
    }
    return false;
}

void Evaluator::MergeVarReads(NodeMemo& into, const NodeMemo& from) {
    for (const auto& read : from.vars)
        if (std::ranges::find(into.vars, read) == into.vars.end())
            into.vars.push_back(read);
}

void Evaluator::Keep(NodeMemo& parent, NodeMemo& child) {
    MergeVarReads(parent, child);
    for (const auto& [group, start] : child.radioIn)
        if (std::ranges::find(parent.radioOut, group, &std::pair<std::string, int>::first) ==
            parent.radioOut.end())
            parent.radioIn.emplace_back(group, start);
    for (const auto& [group, end] : child.radioOut) {
        const auto it = std::ranges::find(parent.radioOut, group, &std::pair<std::string, int>::first);
        if (it != parent.radioOut.end())
            it->second = end;
        else
            parent.radioOut.emplace_back(group, end);
    }
    parent.reusable = parent.reusable && child.reusable;
    child.buildRank = parent.nextRank++;
}

void Evaluator::PrepareReuse(std::unique_ptr<LNode>& root) {
    previous.clear();
    previousRoot = &root;
    if (!root || !root->memo)
        return;
    // Post-order: a control is stale when any of its own reads changed or any child is stale.
    const auto visit = [&](const auto& self, LNode& n) -> bool {
        auto& memo = *n.memo;
        memo.adopted = false;
        memo.nextRank = 0;
        bool stale = !memo.reusable || (memo.siblingView && &n == root.get());
        for (auto& kid : n.kids)
            stale = (kid && kid->memo ? self(self, *kid) : true) || stale;
        if (!stale)
            stale = !std::ranges::all_of(memo.reads, [&](const EvalRead& read) {
                return Requery(read);
            });
        memo.stale = stale;
        // A sibling-scope view dependency is valid only while the parent's subtree is unchanged.
        if (stale)
            for (auto& kid : n.kids)
                if (kid && kid->memo && kid->memo->siblingView)
                    kid->memo->stale = true;
        return stale;
    };
    visit(visit, *root);
    // Only controls that can be reused while their parent is rebuilt are ever looked up: the
    // children of stale controls. Everything under a reusable control moves along with it.
    const auto index = [&](const auto& self, LNode& n, LNode* parent, std::size_t at) -> void {
        if (!n.memo->stale) {
            previous[n.instanceKey].push_back(PreviousNode{&n, parent, at});
            return;
        }
        for (std::size_t i = 0; i < n.kids.size(); ++i)
            if (n.kids[i] && n.kids[i]->memo)
                self(self, *n.kids[i], &n, i);
    };
    index(index, *root, nullptr, 0);
}

std::unique_ptr<LNode> Evaluator::TryReuse(const std::string& key, const Node& node, const Vars* factoryVars,
                                           int parentLayer, float inheritedAlpha, bool parentEnabled,
                                           bool parentVisible, const char* runtimeName, bool artwork,
                                           double age) {
    const auto found = previous.find(key);
    if (found == previous.end())
        return nullptr;
    const auto entry = std::ranges::find_if(found->second, [&](const PreviousNode& p) {
        return p.node->memo->node == &node && !p.node->memo->adopted;
    });
    if (entry == found->second.end())
        return nullptr;
    auto [candidate, parent, index] = *entry;
    // When this control is rebuilt, its children can still be reused: make them findable.
    const auto rebuild = [&]() -> std::unique_ptr<LNode> {
        for (std::size_t i = 0; i < candidate->kids.size(); ++i)
            if (auto* kid = candidate->kids[i].get();
                kid && kid->memo && !kid->memo->stale && !kid->memo->siblingView)
                previous[kid->instanceKey].push_back(PreviousNode{kid, candidate, i});
        return nullptr;
    };
    const auto& memo = *candidate->memo;
    const auto& inheritedBag = recording->memo->inheritedBag;
    // A parent can be rebuilt while its child's host inputs remain unchanged.
    // Do not adopt the child if the propagated properties changed in the meantime.
    if (memo.inheritedBag != inheritedBag &&
        (!memo.inheritedBag || !inheritedBag || *memo.inheritedBag != *inheritedBag))
        return memo.stale ? nullptr : rebuild();
    if (memo.stale || memo.adopted || !memo.reusable || memo.node != &node ||
        memo.parentEnabled != parentEnabled || memo.parentVisible != parentVisible ||
        memo.artwork != artwork || memo.age != age || memo.hasRuntimeName != (runtimeName != nullptr) ||
        (runtimeName && memo.runtimeName != runtimeName))
        return memo.stale ? nullptr : rebuild();
    // Every $variable the subtree read must resolve to the same value from the new parent scope.
    // (A value an inner layer shadowed can only make this stricter, never wrongly lenient.)
    const bool sameVars = std::ranges::all_of(memo.vars, [&](const auto& read) {
        const json::Value* now = nullptr;
        for (const Vars* layer = factoryVars; layer && !now;) {
            if (const auto it = layer->find(read.first); it != layer->end())
                now = &it->second;
            else {
                const auto up = varParents.find(layer);
                layer = up != varParents.end() ? up->second : nullptr;
            }
        }
        return now ? read.second && *now == *read.second : !read.second;
    });
    if (!sameVars)
        return rebuild();
    // Radio toggles inside keep their indices only if every group counter starts where it did.
    for (const auto& [group, start] : memo.radioIn) {
        const auto it = radioIndices.find(group);
        if ((it != radioIndices.end() ? it->second : 0) != start)
            return rebuild();
    }
    std::unique_ptr<LNode>& slot = parent ? parent->kids[index] : *previousRoot;
    if (slot.get() != candidate)
        return nullptr;
    auto reusedNode = std::move(slot);
    // A parent fading in, or moved to another layer, changes only these inherited values.
    if (memo.inheritedAlpha != inheritedAlpha || memo.parentLayer != parentLayer)
        Inherit(*reusedNode, inheritedAlpha, parentLayer);
    // The caller pushed a name scope for the control it was about to build; the reused subtree
    // registers its names in the scope above it, exactly where the rebuilt control would have.
    Adopt(*reusedNode, activeScope ? activeScope->parent : nullptr);
    for (const auto& [group, end] : reusedNode->memo->radioOut)
        radioIndices[group] = end;
    return reusedNode;
}

void Evaluator::Inherit(LNode& n, float inheritedAlpha, int parentLayer) {
    auto& memo = *n.memo;
    memo.inheritedAlpha = inheritedAlpha;
    memo.parentLayer = parentLayer;
    n.alpha = inheritedAlpha * memo.ownAlpha;
    n.descendantAlpha = inheritedAlpha * (memo.propagateAlpha ? memo.ownAlpha : 1.0f);
    n.layer = parentLayer + memo.ownLayer;
    for (auto& kid : n.kids)
        Inherit(*kid, n.descendantAlpha, n.layer);
}

void Evaluator::Adopt(LNode& root, NameScope* into) {
    AnimHost* host = services.anim;
    const auto epoch = host ? host->epoch : 0;
    const auto visit = [&](const auto& self, LNode& n) -> void {
        auto& memo = *n.memo;
        memo.adopted = true;
        memo.nextRank = 0;
        ++reused;
        if (host) {
            // Reused controls are never animated, so they own no animation records and need no
            // entry in evaluatedAnimationOwners.
            host->liveInstances.insert(detail::hashed_view(n.instanceKey, memo.keyHash));
            // Keep binding records alive and their visibility history exactly as a rebuild would.
            for (auto* rec : memo.bindingRecs)
                if (rec->seen != epoch) {
                    rec->previousVisible = rec->seen + 1 == epoch && rec->visible;
                    rec->seen = epoch;
                }
        }
        ResetLayout(n);
        // Names propagate like the original builds did: the source alias first, then the subtree
        // in build order, then the control's own id (later entries win).
        if (into && n.src && n.src->name != n.id)
            into->names.insert_or_assign(n.src->name, &n);
        // Children were built in binding order, usually the same as their order in the tree.
        const auto rank = [](const auto& k) {
            return k->memo->buildRank;
        };
        if (std::ranges::is_sorted(n.kids, {}, rank)) {
            for (auto& kid : n.kids)
                self(self, *kid);
        } else {
            std::vector<LNode*> kids;
            kids.reserve(n.kids.size());
            for (auto& kid : n.kids)
                kids.push_back(kid.get());
            std::ranges::sort(kids, {}, rank);
            for (LNode* kid : kids)
                self(self, *kid);
        }
        if (into)
            into->names.insert_or_assign(n.id, &n);
    };
    visit(visit, root);
    if (into)
        into->direct.insert_or_assign(root.id, &root);
}

} // namespace jsonui::engine::layout
