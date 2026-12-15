#include "jsonui/detail/LabelText.hpp"
#include "jsonui/detail/SelectionWheel.hpp"
#include "jsonui/detail/UiExpr.hpp"
#include "jsonui/detail/UiLayout.hpp"
#include "jsonui/detail/layout/BindingOrder.hpp"
#include "jsonui/detail/layout/Dimensions.hpp"
#include "jsonui/detail/layout/Evaluator.hpp"
#include "jsonui/detail/layout/WidgetVisuals.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <optional>
#include <ranges>
#include <unordered_map>

namespace jsonui::engine::layout {
namespace {
std::shared_ptr<const json::Value> ChildPropertyBag(const json::Value* authored,
                                                    const std::shared_ptr<const json::Value>& inherited,
                                                    const Vars* vars) {
    if (!authored)
        return inherited;
    auto resolved = vars ? Substitute(*authored, *vars) : *authored;
    if (!resolved.IsObject() || resolved.object.empty())
        return inherited;
    auto result = std::make_shared<json::Value>(inherited ? *inherited : json::Value::MakeObject());
    for (auto& [key, value] : resolved.object) {
        if (value.IsString() && !value.IsLiteralString() && IsExpression(value.string) &&
            !UsesBindings(value.string)) {
            json::Value evaluated;
            if (EvalExpression(value.string, {}, evaluated))
                value = std::move(evaluated);
        }
        if (!value.IsNull() || !result->Find(key))
            result->Set(key, std::move(value));
    }
    return result;
}

std::string EscapeKey(std::string_view value) {
    std::string result;
    for (char c : value) {
        switch (c) {
        case '%':
            result += "%25";
            break;
        case '|':
            result += "%7C";
            break;
        case ':':
            result += "%3A";
            break;
        case '\n':
            result += "%0A";
            break;
        default:
            result += c;
            break;
        }
    }
    return result;
}

std::string GeneratedKey(std::string_view scope, std::string_view kind, std::string_view name,
                         std::string_view identity) {
    return std::string(scope) + "|" + std::string(kind) + ":" + EscapeKey(name) + ":" + EscapeKey(identity);
}
}

Collection Evaluator::Row(const std::string& name, int index) const {
    return {name, index, data.CollectionIdentity(name, index)};
}

Evaluator::Evaluator(const UiData& data, const UiServices& services,
                     std::unordered_set<std::string>* controlDiagnostics)
    : data(data), services(services), controlDiagnostics(controlDiagnostics) {
}

void Evaluator::ResolveCycler(LNode& n) const {
    const bool text = n.type == "label_cycler";
    if (!text && n.type != "image_cycler")
        return;
    n.cyclePage = n.cyclePages = 0;
    const auto* entries = n.Get(text ? "text_labels" : "images");
    if (!entries || !entries->IsArray())
        return;
    const auto valid = [text](const json::Value& entry) {
        if (text)
            return true;
        const auto* path = entry.Find("texture_path");
        return path && path->IsString() && !path->string.empty();
    };
    n.cyclePages = static_cast<std::size_t>(std::ranges::count_if(entries->array, valid));
    if (n.cyclePages == 0)
        return;
    if (services.cyclerPages) {
        if (const auto page = services.cyclerPages->find(n.instanceKey); page != services.cyclerPages->end())
            n.cyclePage = page->second % n.cyclePages;
    }
    auto pages = entries->array | std::views::filter(valid);
    const auto& page = *std::next(pages.begin(), static_cast<std::ptrdiff_t>(n.cyclePage));
    if (text) {
        n.p.Set("text", json::Value(page.IsBool() ? (page.boolean ? "true" : "false") : page.StringOr("")));
    } else {
        n.p.Set("texture", *page.Find("texture_path"));
        const auto* system = page.Find("texture_file_system");
        const auto provider = system ? system->StringOr("") : std::string();
        n.p.Set("texture_file_system",
                json::Value(provider.empty() ? std::string(default_texture_file_system) : provider));
    }
}

void Evaluator::ResolveWheelStates(LNode& wheel, const Vars* vars) const {
    const auto* states = wheel.Get("state_controls");
    if (!states || !states->IsArray() || states->array.empty())
        return;
    std::vector<LNode*> queue{&wheel};
    std::unordered_map<std::string_view, LNode*> byName;
    for (std::size_t i = 0; i < queue.size(); ++i) {
        auto* node = queue[i];
        byName.try_emplace(node->id, node);
        for (auto& child : node->kids)
            queue.push_back(child.get());
    }
    for (const auto& state : states->array) {
        const auto* name = state.Find("control_name");
        if (!name)
            continue;
        const auto resolved = ResolveValue(wheel, *name, vars);
        if (resolved.IsNull())
            continue;
        if (!resolved.IsString()) {
            if (controlDiagnostics)
                controlDiagnostics->insert(wheel.src->ns + "." + wheel.src->path +
                                           ": state_controls.control_name must be a string");
            continue;
        }
        if (resolved.string.empty())
            continue;
        const auto art = byName.find(resolved.string);
        if (art == byName.end()) {
            if (controlDiagnostics)
                controlDiagnostics->insert(wheel.src->ns + "." + wheel.src->path +
                                           ": UI control name could not be resolved: '" + resolved.string +
                                           "' (referenced by control '" + wheel.id + "')");
            continue;
        }
        if (!services.hostWidgetPresentation)
            art->second->visible = wheel.wheelSlice + 1 == static_cast<int>(wheel.wheelStates.size());
        wheel.wheelStates.push_back(art->second->id);
    }
}

std::unique_ptr<LNode> Evaluator::InstantiateGridItem(LNode& grid, const std::vector<Collection>& collections,
                                                      const Vars* vars, bool parentVisible,
                                                      std::string_view generatedScope, int index) {
    const auto collection = grid.Str("collection_name");
    auto inner = collections;
    if (!collection.empty())
        inner.push_back(Row(collection, index));
    const auto scope = collection.empty()
                           ? GeneratedKey(generatedScope, "grid", grid.id, std::to_string(index))
                           : std::string(generatedScope);
    return Instantiate(*grid.src->gridTemplate, inner, vars, grid.layer, grid.descendantAlpha, grid.enabled,
                       parentVisible && grid.visible, nullptr, false, scope);
}

void Evaluator::ResolvePageIndicators(LNode& n) {
    if (pageIndicators.empty())
        return;

    NameScope scope{activeScope, &n};
    ScopeGuard guard{activeScope, scope};

    if (auto pending = pageIndicators.extract(&n); !pending.empty()) {
        const auto target = n.Str("cycler_manager_size_control_target");
        const auto findCycler = [&](const auto& self, const LNode& candidate,
                                    const LNode* skip) -> const LNode* {
            if (&candidate == skip)
                return nullptr;
            if ((candidate.type == "label_cycler" || candidate.type == "image_cycler") &&
                candidate.id == target)
                return &candidate;
            for (const auto& child : candidate.kids)
                if (const auto* found = self(self, *child, skip))
                    return found;
            return nullptr;
        };
        const LNode* cycler = nullptr;
        const LNode* visited = nullptr;
        for (auto* search = &scope; search && !cycler && !target.empty(); search = search->parent) {
            cycler = findCycler(findCycler, *search->owner, visited);
            visited = search->owner;
        }
        if (cycler) {
            n.cyclePage = cycler->cyclePage;
            n.cyclePages = std::min<std::size_t>(cycler->cyclePages, 16384);
            const auto current = n.Str("grid_item_when_current");
            const auto other = n.Str("grid_item_when_not_current");
            const auto presentPage = [&](const auto& self, LNode& part, bool selected, int& matches) -> void {
                if ((!current.empty() && part.id == current) || (!other.empty() && part.id == other)) {
                    part.visible = part.id == current ? selected : !selected;
                    ++matches;
                    return;
                }
                for (auto& child : part.kids) {
                    if (matches == 2)
                        break;
                    self(self, *child, selected, matches);
                }
            };
            const auto& build = pending.mapped();
            for (std::size_t i = 0; i < n.cyclePages; ++i) {
                auto cell = InstantiateGridItem(n, build.collections, &build.variables, build.parentVisible,
                                                build.generatedScope, static_cast<int>(i));
                if (!cell)
                    continue;
                cell->pageIndicatorSlot = static_cast<int>(i);
                int matches = 0;
                presentPage(presentPage, *cell, i == n.cyclePage, matches);
                n.kids.push_back(std::move(cell));
            }
        }
    }

    for (auto& child : n.kids)
        ResolvePageIndicators(*child);
}

void Evaluator::ForgetSubtree(const LNode& child) {
    for (const auto& descendant : child.kids)
        ForgetSubtree(*descendant);
    if (auto output = siblingFactoryOutputs.extract(&child); !output.empty())
        for (const auto& descendant : output.mapped().children)
            ForgetSubtree(*descendant);
    fittedGrids.erase(&child);
    pageIndicators.erase(&child);
    if (auto* anim = services.anim) {
        anim->liveInstances.erase(child.instanceKey);
        anim->evaluatedAnimationOwners.erase(child.instanceKey);
    }
}

void Evaluator::AttachSiblingFactoryOutputs(LNode& owner) {
    if (siblingFactoryOutputs.empty())
        return;
    std::vector<const LNode*> factories;
    for (const auto& child : owner.kids)
        if (siblingFactoryOutputs.contains(child.get()))
            factories.push_back(child.get());
    for (std::size_t next = 0; next < factories.size(); ++next) {
        auto entry = siblingFactoryOutputs.extract(factories[next]);
        if (entry.empty())
            continue;
        auto& output = entry.mapped();
        for (auto& child : output.children) {
            if (siblingFactoryOutputs.contains(child.get()))
                factories.push_back(child.get());
            owner.kids.push_back(std::move(child));
        }
        ArrangeFactoryChildren(owner, output.children.size(), output.maximum, output.front);
    }
}

void Evaluator::ArrangeFactoryChildren(LNode& owner, std::size_t generated, int maximum, bool front) {
    auto& kids = owner.kids;
    const auto authored = kids.size() - generated;
    if (front)
        std::rotate(kids.begin(), kids.begin() + static_cast<std::ptrdiff_t>(authored), kids.end());
    std::size_t overflow = 0;
    if (maximum > 0 && kids.size() > static_cast<std::size_t>(maximum)) {
        overflow = kids.size() - static_cast<std::size_t>(maximum);
        const auto first = front ? kids.end() - static_cast<std::ptrdiff_t>(overflow) : kids.begin();
        const auto last = first + static_cast<std::ptrdiff_t>(overflow);
        for (auto child = first; child != last; ++child)
            ForgetSubtree(**child);
        kids.erase(first, last);
    }
    if (const auto fit = fittedGrids.find(&owner); fit != fittedGrids.end()) {
        fit->second.first = front ? kids.size() : authored - overflow;
        if (maximum > 0)
            fit->second.limit = std::min(fit->second.limit, maximum - static_cast<int>(kids.size()));
    }
}

void Evaluator::FitGridChildren(LNode& grid, FittedGrid& fit, float width, float height) {
    if (fit.limit == 0)
        return;
    // The scopes used while building the authored tree are gone by the time the grid is measured.
    std::vector<NameScope> ancestors;
    ancestors.reserve(fit.ancestors.size());
    NameScope* parent = nullptr;
    for (const LNode* owner : std::views::reverse(fit.ancestors))
        parent = &ancestors.emplace_back(NameScope{parent, owner});
    NameScope scope{parent, &grid};
    ScopeGuard guard{activeScope, scope};
    const auto append = [&] {
        auto item =
            InstantiateGridItem(grid, fit.build.collections, &fit.build.variables, fit.build.parentVisible,
                                fit.build.generatedScope, static_cast<int>(fit.count));
        if (!item)
            return false;
        ResolvePageIndicators(*item);
        if (!services.hostWidgetPresentation)
            ApplyWidgetVisuals(*item);
        grid.kids.insert(grid.kids.begin() + static_cast<std::ptrdiff_t>(fit.first + fit.count),
                         std::move(item));
        ++fit.count;
        return true;
    };
    if (fit.count == 0 && !append())
        return;
    auto& first = *grid.kids[fit.first];
    Measure(first, width, height, kUnknown, kUnknown, kUnknown, kUnknown);
    const bool vertical = GridVertical(grid);
    const float extent = vertical ? height : width;
    const float step = vertical ? first.h : first.w;
    const auto desired = static_cast<std::size_t>(
        std::isfinite(extent) && step > 0
            ? std::clamp(std::floor(extent / step), 1.f, static_cast<float>(fit.limit))
            : 1.f);
    if (fit.count > desired) {
        const auto start = grid.kids.begin() + static_cast<std::ptrdiff_t>(fit.first + desired);
        const auto end = grid.kids.begin() + static_cast<std::ptrdiff_t>(fit.first + fit.count);
        for (auto it = start; it != end; ++it)
            ForgetSubtree(**it);
        grid.kids.erase(start, end);
        fit.count = desired;
    }
    while (fit.count < desired)
        if (!append())
            break;
}

std::unique_ptr<LNode> Evaluator::Instantiate(const Node& node,
                                              const std::vector<Collection>& outerCollections,
                                              const Vars* factoryVars, int parentLayer, float inheritedAlpha,
                                              bool parentEnabled, bool parentVisible, const char* runtimeName,
                                              bool artwork, std::string_view generatedScope,
                                              const LNode* propertyBagOwner, const Vars* creationProperties) {
    if (instantiated >= 100000)
        return nullptr;
    ++instantiated;
    auto n = std::make_unique<LNode>();
    n->src = &node;
    n->type = node.type;
    const bool toggle = node.type == "toggle";
    n->id = runtimeName ? runtimeName : node.name;
    hasTooltips |= n->type == "tooltip_trigger";
    if (!propertyBagOwner && activeScope)
        propertyBagOwner = activeScope->owner;
    const auto inherited = propertyBagOwner ? propertyBagOwner->childBag : nullptr;
    if (inherited) {
        const auto* local = node.props.Find("property_bag");
        for (const auto& [key, value] : inherited->object) {
            if (toggle && (key == "#toggle_state" || key == "#toggle_on_hover"))
                continue;
            const auto* declared = local && local->IsObject() ? local->Find(key) : nullptr;
            if (!declared || declared->IsNull())
                n->bag.Set(key, value);
        }
    }
    if (activeScope)
        n->descendantCreationProperties = activeScope->owner->descendantCreationProperties;
    if (n->descendantCreationProperties)
        for (const auto& [key, value] : *n->descendantCreationProperties)
            n->bag.Set(key, value);
    if (creationProperties && !creationProperties->empty()) {
        auto combined = n->descendantCreationProperties
                            ? std::make_shared<Vars>(*n->descendantCreationProperties)
                            : std::make_shared<Vars>();
        for (const auto& [key, value] : *creationProperties)
            combined->insert_or_assign(key, value);
        n->descendantCreationProperties = std::move(combined);
    }
    NameScope scope{activeScope, n.get()};
    ScopeGuard guard{activeScope, scope};

    std::vector<Collection> scoped = outerCollections;
    if (const json::Value* cn = node.props.Find("collection_name");
        cn && cn->IsString() && !cn->string.empty() && !n->IsGrid()) {
        if (scoped.empty() || scoped.back().name != cn->string)
            scoped.push_back(Row(cn->string, data.CollectionSize(cn->string) == 1 ? 0 : -1));
    }
    if (const json::Value* ci = node.props.Find("collection_index"); ci && ci->IsNumber()) {
        std::string collection;
        if (const auto* cn = node.props.Find("collection_name"); cn && cn->IsString())
            collection = cn->string;
        if (collection.empty())
            for (const auto& binding : node.bindings) {
                const auto* type = binding.Find("binding_type");
                const auto* name = binding.Find("binding_collection_name");
                if (type &&
                    (type->StringOr("") == "collection_details" ||
                     (scoped.empty() && type->StringOr("") == "collection")) &&
                    name && name->IsString()) {
                    collection = name->string;
                    break;
                }
            }
        const int index = static_cast<int>(std::clamp(ci->number, -1.0, 1048576.0));
        auto found = std::find_if(scoped.rbegin(), scoped.rend(), [&](const Collection& c) {
            return collection.empty() || c.name == collection;
        });
        if (found != scoped.rend()) {
            const std::string name = found->name;
            scoped.push_back(Row(name, index));
        } else if (!collection.empty()) {
            scoped.push_back(Row(collection, index));
        }
    }
    const std::vector<Collection>& collections = scoped;
    if (!collections.empty()) {
        n->collection = collections.back().name;
        n->index = collections.back().index;
    }

    n->instanceKey = node.path.empty() ? node.name : node.path;
    n->instanceKey += generatedScope;
    for (const auto& c : collections) {
        n->instanceKey += "|" + EscapeKey(c.name) + ":" +
                          (c.identity.empty() ? std::to_string(c.index) : "id:" + EscapeKey(c.identity));
        if (c.age > 0)
            n->initialAnimationAge = c.age;
    }
    if (services.controlProperties) {
        if (const auto* state = services.controlProperties(n->instanceKey)) {
            for (const auto& [key, value] : *state)
                n->bag.Set(key, value);
        }
    }
    std::optional<int> wheelSelection;
    if (n->type == "selection_wheel") {
        if (services.wheelSelections)
            if (const auto found = services.wheelSelections->find(n->instanceKey);
                found != services.wheelSelections->end())
                wheelSelection = found->second;
        n->bag.Set("#hover_slice", json::Value(wheelSelection.value_or(-1)));
    }
    if (!n->bag.Find("#focused"))
        n->bag.Set("#focused", json::Value(false));
    if (!n->bag.Find("#hovered"))
        n->bag.Set("#hovered", json::Value(false));
    if (!n->bag.Find("#pressed"))
        n->bag.Set("#pressed", json::Value(false));
    if (n->type == "edit_box" && !n->bag.Find("#text_edit_selected"))
        n->bag.Set("#text_edit_selected", json::Value(false));
    if (n->type == "scrollbar_box")
        n->bag.Set("#is_scroll_bar_box", json::Value(true));
    if (n->type == "scroll_view") {
        ScrollStatus status;
        if (services.scrollStatus) {
            if (const auto it = services.scrollStatus->find(n->instanceKey);
                it != services.scrollStatus->end())
                status = it->second;
        }
        n->bag.Set("#scrolled_to_end", json::Value(status.atEnd));
        n->bag.Set("#scrollbar_hit_bottom", json::Value(status.hitBottom));
        if (status.barVisible)
            n->bag.Set("#scroll_bar_visible", json::Value(*status.barVisible));
    }

    for (auto it = collections.rbegin(); it != collections.rend(); ++it) {
        if (it->name != "chat_text_grid")
            continue;
        n->rawChatIndex = it->index;
        break;
    }
    std::optional<Vars> instanceVars;
    std::unordered_set<std::string> lateVariables;
    if (!node.conditionalVariables.empty()) {
        instanceVars.emplace(factoryVars ? *factoryVars : Vars{});
        for (const auto& condition : node.conditionalVariables) {
            const auto* requiresValue = condition.Find("requires");
            if (requiresValue && !Truthy(ResolveValue(*n, *requiresValue, &*instanceVars)))
                continue;
            for (const auto& [key, value] : condition.object) {
                if (!key.starts_with('$'))
                    continue;
                const auto split = key.find('|');
                const auto name = key.substr(0, split);
                if (split != std::string::npos && key.substr(split + 1) == "default" &&
                    instanceVars->contains(name))
                    continue;
                instanceVars->insert_or_assign(name, ResolveValue(*n, value, &*instanceVars));
                lateVariables.insert(name);
            }
        }
    }
    const Vars* vars = instanceVars ? &*instanceVars : factoryVars;
    if (toggle) {
        // The toggle component creates these properties after loading the authored bags.
        const auto initialize = [&](const char* key, const char* property) {
            if (n->bag.Find(key))
                return;
            const auto* authored = node.props.Find(property);
            const auto value = authored ? Resolve(*n, *authored, vars) : json::Value();
            n->bag.Set(key, json::Value(value.IsBool() ? value.boolean : value.Integer().value_or(0) != 0));
        };
        initialize("#toggle_state", "toggle_default_state");
        initialize("#toggle_on_hover", "toggle_on_hover");
    }
    n->childBag = ChildPropertyBag(node.props.Find("property_bag_for_children"), inherited, vars);
    bool deferredView = false;
    for (const json::Value& b : node.bindings) {
        if (!b.IsObject() || !b.Find("binding_type") || b.Find("binding_type")->StringOr("") != "view")
            continue;
        if (!FindViewSource(*n, b, vars))
            deferredView = true;
    }
    const auto applyOverrides = [&] {
        if (services.controlOverrides) {
            if (const auto* values = services.controlOverrides(n->instanceKey)) {
                for (const auto& [key, value] : *values)
                    n->bag.Set(key, value);
            }
        }
    };
    applyOverrides();
    ApplyBindings(*n, collections, vars, parentVisible);
    applyOverrides();
    MaterializeDefaults(*n, vars);
    ResolveProps(*n, vars);
    if (services.radioSelection && n->type == "toggle" && n->Bool("radio_toggle_group", false)) {
        const auto group = n->Str("toggle_name");
        if (!group.empty()) {
            int& next = radioIndices[group];
            const int forced = static_cast<int>(n->Num("toggle_group_forced_index", -1));
            const int index = forced >= 0 ? forced : next;
            next = std::max(next, index + 1);
            const auto found = services.radioSelection->find(group);
            const int selected = found != services.radioSelection->end()
                                     ? found->second
                                     : static_cast<int>(n->Num("toggle_group_default_selected", 0));
            n->bag.Set("#toggle_state", json::Value(index == selected));
            n->bag.Set("#toggle_index", json::Value(index));
        }
    }
    n->enabled = parentEnabled && n->Bool("enabled", true);

    if (const json::Value* ignored = n->p.Find("ignored"); ignored && Truthy(*ignored))
        return nullptr;

    bool visible = true;
    if (const json::Value* v = n->p.Find("visible"))
        visible = Truthy(*v) || (v->IsString() && v->string.empty());

    if (const json::Value* v = n->bag.Find("#visible"))
        visible = Truthy(*v);

    if (artwork && !n->bag.Find("#visible")) {
        const auto* declared = node.props.Find("visible");
        if (declared && declared->IsBool() && !declared->boolean)
            visible = true;
    }
    n->visible = visible;
    if (services.anim)
        services.anim->liveInstances.insert(n->instanceKey);
    if (services.anim && services.anim->destroyed.contains(n->instanceKey)) {
        services.anim->destroyedSeen.insert(n->instanceKey);
        return nullptr;
    }
    ResolveCycler(*n);
    if (visible && parentVisible)
        ApplyAnimations(*n, AnimKey(*n), vars);

    n->layer = parentLayer + static_cast<int>(n->Num("layer", 0));
    float alpha = 1.0f;
    if (const json::Value* a = n->p.Find("alpha")) {
        if (a->IsNumber())
            alpha = static_cast<float>(a->number);
        else if (a->IsString() && !a->string.empty() && a->string[0] == '@') {
            const auto override =
                services.alphaOverride ? services.alphaOverride(a->string, n->instanceKey) : std::nullopt;
            if (override) {
                alpha = *override;
            } else if (visible && parentVisible && services.anim && services.animDef) {
                std::unordered_map<std::string, json::Value> out;
                RunAnimation(a->string, n->src->ns, AnimKey(*n) + "|" + a->string, n.get(), out, vars);
                const auto it = out.find("alpha");
                alpha =
                    it != out.end() && it->second.IsNumber() ? static_cast<float>(it->second.number) : 1.0f;
            } else {
                alpha = AnimatedAlpha(a->string, n->instanceKey);
            }
        }
    }
    if (const json::Value* a = n->bag.Find("#alpha"); a && a->IsNumber())
        alpha = static_cast<float>(a->number);
    n->localAlpha = std::clamp(alpha, 0.0f, 1.0f);
    n->propagateAlpha = n->Bool("propagate_alpha", false) ||
                        (n->bag.Find("#propagateAlpha") && Truthy(*n->bag.Find("#propagateAlpha")));
    n->ApplyAlpha(inheritedAlpha);

    if (n->IsLabel()) {
        n->text = ResolveText(*n, vars);
    } else if (n->type == "edit_box") {
        if (const auto* field = n->bag.Find("#property_field"); field && field->IsString())
            n->text = field->string;
    }

    auto addKid = [&](std::unique_ptr<LNode> kid) {
        if (kid)
            n->kids.push_back(std::move(kid));
    };
    const std::string gridCollection = n->type == "grid" ? n->Str("collection_name") : std::string();
    int cols = 1, rows = 1;
    if (!gridCollection.empty())
        GridDimensions(*n, cols, rows);
    const auto buildGridChild = [&](const Node& child, size_t index) {
        if (gridCollection.empty())
            return Instantiate(child, collections, vars, n->layer, n->descendantAlpha, n->enabled,
                               parentVisible && n->visible, nullptr, IsWidgetArtwork(*n, child.name),
                               generatedScope);
        LNode cell;
        if (const auto* position = child.props.Find("grid_position"))
            cell.p.Set("grid_position", ResolveValue(*n, *position, vars));
        size_t col = 0, row = 0;
        if (!GridCell(*n, cell, index, cols, rows, col, row))
            return std::unique_ptr<LNode>{};
        auto inner = collections;
        const auto slot =
            GridVertical(*n) ? col * static_cast<size_t>(rows) + row : row * static_cast<size_t>(cols) + col;
        inner.push_back(Row(gridCollection, static_cast<int>(slot)));
        return Instantiate(child, inner, vars, n->layer, n->descendantAlpha, n->enabled,
                           parentVisible && n->visible, nullptr, false, generatedScope);
    };
    const auto childCount = node.children.size();
    std::vector<const LNode*> pending(childCount);
    scope.pendingChildren = pending;
    const auto buildChild = [&](std::size_t index) {
        scope.childIndex = index;
        auto child = buildGridChild(*node.children[index], index);
        pending[index] = child.get();
        return child;
    };
    const auto& order = [&]() -> const std::vector<std::size_t>& {
        if (node.hasBindingPlan || childCount < 2)
            return node.childBindingOrder;
        auto [entry, inserted] = childOrders.try_emplace(&node);
        if (inserted)
            entry->second = ChildBindingOrder(node);
        return entry->second;
    }();
    if (order.empty()) {
        for (std::size_t i = 0; i < childCount; ++i)
            addKid(buildChild(i));
    } else {
        std::vector<std::unique_ptr<LNode>> built(childCount);
        for (const auto index : order)
            built[index] = buildChild(index);
        for (auto& child : built)
            addKid(std::move(child));
    }
    scope.pendingChildren = {};
    if (deferredView) {
        ApplyBindings(*n, collections, vars, parentVisible);
        applyOverrides();
        MaterializeDefaults(*n, vars);
        ResolveProps(*n, vars, true);
        n->enabled = parentEnabled && n->Bool("enabled", true);

        ResolveCycler(*n);
        if (n->IsLabel())
            n->text = ResolveText(*n, vars);
        bool nowVisible = true;
        if (const json::Value* v = n->p.Find("visible"))
            nowVisible = Truthy(*v) || (v->IsString() && v->string.empty());
        if (const json::Value* v = n->bag.Find("#visible"))
            nowVisible = Truthy(*v);
        if (artwork && !n->bag.Find("#visible")) {
            const auto* declared = node.props.Find("visible");
            if (declared && declared->IsBool() && !declared->boolean)
                nowVisible = true;
        }
        n->visible = nowVisible;
    }

    if (n->type == "grid_page_indicator" && node.gridTemplate) {
        pageIndicators.emplace(n.get(), GridBuildContext{collections, vars ? *vars : Vars{},
                                                         std::string(generatedScope), parentVisible});
    } else if (node.gridTemplate) {
        int cols = 1, rows = 1;
        GridDimensions(*n, cols, rows);
        const std::string collection = n->Str("collection_name");
        const std::string rescale = n->Str("grid_rescaling_type");
        const std::string direction = n->Str("grid_fill_direction");
        const bool fit = rescale != "horizontal" && rescale != "vertical" &&
                         (direction == "horizontal" || direction == "vertical") &&
                         !node.props.Find("grid_dimension_binding");
        int count = std::max(0, cols * rows);
        if (!collection.empty())
            count = std::min(count, data.CollectionSize(collection));

        if (rescale == "horizontal" || rescale == "vertical") {
            const auto* limit = n->bag.Find("#maximum_grid_items");
            if (!limit || !limit->Integer())
                limit = n->Get("maximum_grid_items");
            const int maxItems =
                limit ? static_cast<int>(std::clamp<std::int64_t>(limit->Integer().value_or(-1), -1, 16384))
                      : -1;
            if (collection.empty())
                count = std::max(0, maxItems);
            else
                count = maxItems >= 0 ? std::min(maxItems, data.CollectionSize(collection))
                                      : data.CollectionSize(collection);
        }
        if (fit) {
            const int limit =
                collection.empty() ? 16384 : std::clamp(data.CollectionSize(collection), 0, 16384);
            std::vector<const LNode*> ancestors;
            for (const auto* outer = scope.parent; outer; outer = outer->parent)
                ancestors.push_back(outer->owner);
            fittedGrids.emplace(n.get(), FittedGrid{{collections, vars ? *vars : Vars{},
                                                     std::string(generatedScope), parentVisible},
                                                    std::move(ancestors),
                                                    n->kids.size(),
                                                    0,
                                                    limit});
        } else {
            count = std::clamp(count, 0, 16384);
            for (int i = 0; i < count; i++)
                addKid(InstantiateGridItem(*n, collections, vars, parentVisible, generatedScope, i));
        }
    }
    if (!node.factoryControls.empty()) {
        std::string name = node.name;
        const auto* factory = FactoryConfig(n->p, n->type);
        const auto& config = factory ? *factory : n->p;
        const bool insertInParent = factory == &n->p && scope.parent;
        const auto& destination = insertInParent ? *scope.parent->owner : *n;
        const bool rowsVisible = parentVisible && (insertInParent || n->visible);
        if (factory && factory != &n->p)
            if (const auto* fn = factory->Find("name"); fn && fn->IsString())
                name = fn->string;
        const auto* max = config.Find("max_children_size");
        const int maximum = max ? static_cast<std::int32_t>(max->Integer().value_or(0)) : 0;
        const int limit = maximum > 0 ? std::min(maximum, 16384) : 16384;
        const auto* insertion = config.Find("insert_location");
        const bool front = insertion && insertion->IsString() && insertion->string == "front";
        const auto* templateName = config.Find("control_name");
        const bool cloneByName = templateName && templateName->IsString() && !templateName->string.empty();
        const auto* copiedNames = config.Find("factory_variables");
        int generated = 0;
        SiblingFactoryOutput siblingOutput{{}, maximum, front};
        const auto addFactoryChild = [&](const FactoryControl& entry, const std::vector<Collection>& inner,
                                         const FactoryItem* request, const std::string& path,
                                         const char* runtimeName = nullptr) {
            const auto* supplied = request ? &request->vars : nullptr;
            std::optional<Vars> specialization;
            const Vars* itemVars = vars;
            if (node.factoryVariables) {
                const auto variant = [&]() -> Vars& {
                    if (!specialization)
                        specialization.emplace(*node.factoryVariables);
                    return *specialization;
                };
                if (supplied) {
                    for (const auto& [key, value] : *supplied)
                        if (key.starts_with('$') && !node.factoryVariables->contains(key))
                            variant().emplace(key, value);
                }
                if (copiedNames && copiedNames->IsArray())
                    for (const auto& name : copiedNames->array)
                        if (name.IsString() && lateVariables.contains(name.string))
                            variant().insert_or_assign(name.string, vars->at(name.string));
                itemVars = specialization ? &*specialization : node.factoryVariables.get();
            } else if (supplied && !cloneByName) {
                specialization.emplace(vars ? *vars : Vars{});
                for (const auto& [key, value] : *supplied)
                    specialization->insert_or_assign(key, value);
                itemVars = &*specialization;
            }
            auto tmpl = entry.second;
            if (entry.deferred && specialization && services.specializedFactoryTemplate) {
                tmpl = services.specializedFactoryTemplate(*entry.deferred, *specialization);
                if (tmpl)
                    factoryVariants.push_back(tmpl);
            } else if (!tmpl && entry.deferred && services.factoryTemplate) {
                tmpl = services.factoryTemplate(*entry.deferred);
            }
            if (!tmpl)
                return false;
            ScopeGuard factoryScope{activeScope, insertInParent ? *scope.parent : scope};
            auto kid = Instantiate(*tmpl, inner, itemVars, destination.layer, destination.descendantAlpha,
                                   destination.enabled, rowsVisible, runtimeName, false, path,
                                   cloneByName && insertInParent ? n.get() : nullptr,
                                   request ? &request->properties : nullptr);
            if (!kid)
                return true;
            kid->ownedSource = std::move(tmpl);
            kid->fromFactory = true;
            ++generated;
            if (insertInParent)
                siblingOutput.children.push_back(std::move(kid));
            else
                addKid(std::move(kid));
            return true;
        };
        bool expanded = false;
        if (const json::Value* count = n->bag.Find("#collection_length");
            count && count->IsNumber() && !std::isnan(count->number) && node.factoryControls.size() == 1) {
            const std::string c = n->Str("collection_name");
            const int total = static_cast<int>(std::clamp(count->number, 0.0, static_cast<double>(limit)));
            expanded = true;
            for (int i = 0; i < total; i++) {
                std::vector<Collection> inner = collections;
                if (!inner.empty() && inner.back().name == c && inner.back().index < 0)
                    inner.back() = Row(c, i);
                else if (!c.empty())
                    inner.push_back(Row(c, i));
                const auto scope = c.empty()
                                       ? GeneratedKey(generatedScope, "factory", name, std::to_string(i))
                                       : std::string(generatedScope);
                if (!addFactoryChild(node.factoryControls.front(), inner, nullptr, scope))
                    break;
            }
        }
        if (const json::Value* ids = n->bag.Find("#collection_length"); ids && ids->IsArray()) {
            expanded = true;
            int index = 0;
            for (const json::Value& id : ids->array) {
                if (generated >= limit)
                    break;
                if (id.IsString())
                    for (const auto& entry : node.factoryControls)
                        if (cloneByName || entry.first == id.string) {
                            std::vector<Collection> inner = collections;
                            if (const std::string c = n->Str("collection_name"); !c.empty())
                                inner.push_back(Row(c, index));
                            const auto identity = inner.empty() || inner.back().identity.empty()
                                                      ? std::to_string(index)
                                                      : "id:" + inner.back().identity;
                            const auto scope =
                                GeneratedKey(generatedScope, "selector", name, id.string + ":" + identity);
                            addFactoryChild(entry, inner, nullptr, scope);
                            break;
                        }
                index++;
            }
        }
        if (!expanded) {
            std::unordered_map<std::string, size_t> occurrences;
            size_t ordinal = 0;
            for (const FactoryItem& item : data.Factory(name)) {
                const auto position = ordinal++;
                if (generated >= limit)
                    break;
                for (const auto& entry : node.factoryControls)
                    if (cloneByName || entry.first == item.id) {
                        std::vector<Collection> inner = collections;
                        std::string rowIdentity = item.identity;
                        if (!item.collection.empty()) {
                            auto row = Row(item.collection, item.index);
                            if (!item.identity.empty())
                                row.identity = item.identity;
                            rowIdentity = row.identity;
                            row.age = item.age;
                            inner.push_back(std::move(row));
                        }

                        const auto logical = !rowIdentity.empty() ? "id:" + rowIdentity
                                             : !item.collection.empty()
                                                 ? "row:" + item.collection + ":" + std::to_string(item.index)
                                                 : "ordinal:" + std::to_string(position);
                        auto scope = GeneratedKey(generatedScope, "factory", name, item.id);
                        const auto duplicate = occurrences[scope + "|" + EscapeKey(logical)]++;
                        scope = GeneratedKey(scope, "instance", logical, std::to_string(duplicate));
                        const char* runtimeName = name == "chat_item_factory" ? "chat_grid_item" : nullptr;
                        if (!item.name.empty())
                            runtimeName = item.name.c_str();
                        addFactoryChild(entry, inner, &item, scope, runtimeName);
                        break;
                    }
            }
        }
        if (generated != 0) {
            if (insertInParent)
                siblingFactoryOutputs.emplace(n.get(), std::move(siblingOutput));
            else
                ArrangeFactoryChildren(*n, static_cast<std::size_t>(generated), maximum, front);
        }
    }
    AttachSiblingFactoryOutputs(*n);
    if (n->type == "selection_wheel") {
        const int count = jsonui::detail::wheel_slice_count(n->p);
        n->wheelSlice = wheelSelection.value_or(jsonui::detail::wheel_initial_slice(n->p, count));
        if (!n->enabled || n->wheelSlice < 0 || n->wheelSlice >= count)
            n->wheelSlice = -1;
        ResolveWheelStates(*n, vars);
    }
    return n;
}
}

namespace jsonui::engine {
std::unique_ptr<LNode> EvaluateTree(const Node& root, const UiData& data, const UiServices& services,
                                    float guiW, float guiH,
                                    std::unordered_set<std::string>* controlDiagnostics) {
    layout::Evaluator evaluator(data, services, controlDiagnostics);
    if (AnimHost* host = services.anim) {
        host->epoch++;
        host->liveInstances.clear();
        host->evaluatedAnimationOwners.clear();
        host->animating = false;
        host->observedEvents.clear();
        host->replayNeeded = false;
        const std::string key = root.ns + "." + (root.path.empty() ? root.name : root.path);
        if (host->rootKey != key) {
            const bool switching = !host->rootKey.empty();
            host->rootKey = key;
            if (switching) {
                host->recs.clear();
                host->bindingRecs.clear();
                host->anchoredOffsets.clear();
                host->imageSlices.clear();
                host->events.clear();
                host->eventSerials.clear();
                host->notifications = {};
            }
            host->Fire("screen.entrance_push");
        }
        host->destroyed.clear();
        host->destroyedSeen.clear();
        for (const auto& rec : host->recs)
            if (rec.second.finished && !rec.second.destroyName.empty())
                host->destroyed.insert(rec.second.destroyName);
    }
    auto tree = evaluator.Instantiate(root, {}, nullptr, 0, 1.0f);
    if (tree) {
        evaluator.ResolvePageIndicators(*tree);
        if (!services.hostWidgetPresentation)
            layout::ApplyWidgetVisuals(*tree);
        evaluator.Measure(*tree, guiW, guiH, layout::kUnknown, layout::kUnknown, layout::kUnknown,
                          layout::kUnknown, true);
        evaluator.ResolveScrollbarVisibility(*tree, guiW, guiH);
        evaluator.LayoutTooltips(*tree, guiW, guiH);
    }
    if (AnimHost* host = services.anim)
        std::erase_if(host->recs, [&](const auto& entry) {
            const auto& rec = entry.second;
            const bool stale =
                rec.seen != host->epoch && host->evaluatedAnimationOwners.contains(rec.ownerKey);
            return (stale || !host->liveInstances.contains(rec.ownerKey)) &&
                   (rec.destroyName.empty() || !host->destroyedSeen.contains(rec.destroyName));
        });
    if (AnimHost* host = services.anim) {
        std::erase_if(host->bindingRecs, [&](const auto& entry) {
            return !host->liveInstances.contains(entry.second.ownerKey) ||
                   host->epoch - entry.second.seen > 600;
        });
        std::erase_if(host->anchoredOffsets, [&](const auto& entry) {
            return !host->liveInstances.contains(entry.first);
        });
        std::erase_if(host->imageSlices, [&](const auto& entry) {
            return !host->liveInstances.contains(entry.first);
        });
    }
    if (!tree)
        return nullptr;
    if (AnimHost* host = services.anim; host && host->events.contains("screen.exit_pop")) {
        std::unordered_set<std::string> visible;
        const auto visit = [&](const auto& self, const LNode& node) -> void {
            if (!node.visible)
                return;
            visible.insert(node.instanceKey);
            for (const auto& child : node.kids)
                self(self, *child);
        };
        visit(visit, *tree);
        for (auto& [key, rec] : host->recs)
            if (rec.transitionEvent == "screen.exit_pop" && !visible.contains(rec.ownerKey))
                rec.transitionUntil = host->now;
    }
    tree->w = guiW;
    tree->h = guiH;
    evaluator.Place(*tree, 0, 0);
    evaluator.FitScrollbars(*tree);
    if (!services.hostWidgetPresentation)
        evaluator.FitSliders(*tree);
    return tree;
}
}
