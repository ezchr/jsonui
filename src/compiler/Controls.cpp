#include "jsonui/detail/JsonUi.hpp"
#include "jsonui/detail/UiExpr.hpp"
#include "jsonui/detail/UiReference.hpp"
#include "jsonui/detail/layout/BindingOrder.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <deque>
#include <jsonui/detail/FastHash.hpp>
#include <optional>
#include <utility>

namespace jsonui::engine {
using reference::SplitName;

namespace {
bool IsNameChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

// Expression strings have no escape sequences, so a value is quoted with whichever quote it does not
// contain; text containing both kinds becomes a parenthesized concatenation of safe pieces.
std::string QuoteLiteral(const std::string& text) {
    if (!text.contains('\''))
        return "'" + text + "'";
    if (!text.contains('"'))
        return "\"" + text + "\"";
    std::string out = "(";
    std::string piece;
    char quote = 0;
    const auto flush = [&] {
        if (!quote)
            return;
        if (out.size() > 1)
            out += " + ";
        out += quote + piece + quote;
        piece.clear();
        quote = 0;
    };
    for (char c : text) {
        const char needed = c == '\'' ? '"' : c == '"' ? '\'' : 0;
        if (needed && quote && quote != needed)
            flush();
        if (!quote)
            quote = needed ? needed : '\'';
        piece += c;
    }
    flush();
    return out + ")";
}

std::string Literal(const json::Value& v, bool expression) {
    switch (v.GetType()) {
    case json::Value::Type::Bool:
        return v.BoolOr() ? "true" : "false";
    case json::Value::Type::Number:
        return v.Dump();

    case json::Value::Type::String:
        return expression && !(v.StringOrEmpty().size() > 1 && v.StringOrEmpty()[0] == '#')
                   ? QuoteLiteral(v.StringOrEmpty())
                   : v.StringOrEmpty();
    case json::Value::Type::Null:
        return expression ? "null" : "";
    default:
        return v.Dump();
    }
}

// Template variables, layered instead of copied: a control that assigns variables gets a small
// layer of its own over the scope it was built in (copying the whole inherited map per control
// made screen compilation quadratic in template depth).
class Scope {
  public:
    explicit Scope(const Vars& base) : base_(&base) {
    }

    explicit Scope(const Scope* parent) : parent_(parent) {
    }

    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

    const json::Value* Find(std::string_view name) const {
        const detail::hashed_view key(name); // hashed once for the whole chain
        for (const Scope* s = this; s; s = s->parent_) {
            if (const auto it = s->own_.find(key); it != s->own_.end())
                return &it->second;
            if (s->base_)
                if (const auto it = s->base_->find(std::string(name)); it != s->base_->end())
                    return &it->second;
        }
        return nullptr;
    }

    bool Contains(std::string_view name) const {
        return Find(name) != nullptr;
    }

    void Set(const std::string& name, json::Value value) {
        own_.insert_or_assign(name, std::move(value));
    }

    Vars Flatten() const {
        Vars out = parent_ ? parent_->Flatten() : Vars{};
        if (base_)
            for (const auto& [k, v] : *base_)
                out.insert_or_assign(k, v);
        for (const auto& [k, v] : own_)
            out.insert_or_assign(k, v);
        return out;
    }

  private:
    struct Hash {
        using is_transparent = void;

        std::size_t operator()(std::string_view v) const noexcept {
            return detail::fast_string_hash{}(v);
        }

        std::size_t operator()(const detail::hashed_view& v) const noexcept {
            return v.hash;
        }
    };

    std::unordered_map<std::string, json::Value, Hash, detail::hashed_view_equal> own_;
    const Vars* base_ = nullptr;
    const Scope* parent_ = nullptr;
};

struct VarScope {
    const Scope& local;
    const Vars* globals = nullptr;

    const json::Value* Find(const std::string& name) const {
        if (const auto* v = local.Find(name))
            return v;
        if (globals)
            if (auto it = globals->find(name); it != globals->end())
                return &it->second;
        return nullptr;
    }
};

json::Value SubstituteImpl(const json::Value& value, const VarScope& vars,
                           std::unordered_set<std::string>* unresolved, int depth) {
    if (depth > 16)
        return value;
    switch (value.GetType()) {
    case json::Value::Type::String: {
        const std::string& s = value.StringOrEmpty();
        if (!s.contains('$'))
            return value;
        if (s.size() > 1 && s[0] == '$' && std::all_of(s.begin() + 1, s.end(), [](char c) {
                return IsNameChar(c);
            })) {
            const json::Value* found = vars.Find(s);
            if (!found) {
                if (unresolved)
                    unresolved->insert(s);
                return value;
            }
            return SubstituteImpl(*found, vars, unresolved, depth + 1);
        }
        const bool expression = IsExpression(s);
        std::string out;
        for (size_t i = 0; i < s.size();) {
            if (s[i] != '$') {
                out += s[i++];
                continue;
            }
            size_t j = i + 1;
            while (j < s.size() && IsNameChar(s[j]))
                j++;
            const std::string name = s.substr(i, j - i);
            const json::Value* found = name.size() > 1 ? vars.Find(name) : nullptr;
            if (found) {
                out += Literal(SubstituteImpl(*found, vars, unresolved, depth + 1), expression);
            } else {
                if (unresolved && name.size() > 1)
                    unresolved->insert(name);
                out += name;
            }
            i = j;
        }
        return json::Value(out);
    }
    case json::Value::Type::Array: {
        json::Value out = json::Value::MakeArray();
        out.As<json::Value::Array>().reserve(value.ArrayOrEmpty().size());
        for (const json::Value& v : value.ArrayOrEmpty())
            out.Push(SubstituteImpl(v, vars, unresolved, depth));
        return out;
    }
    case json::Value::Type::Object: {
        json::Value out = json::Value::MakeObject();
        for (const auto& member : value.ObjectOrEmpty()) {
            if (!member.first.empty() && member.first[0] == '$') {
                out.As<json::Value::Object>().emplace_back(member.first, member.second);
                continue;
            }
            out.As<json::Value::Object>().emplace_back(
                member.first, SubstituteImpl(member.second, vars, unresolved, depth));
        }
        return out;
    }
    default:
        return value;
    }
}
}

json::Value Substitute(const json::Value& value, const Vars& vars,
                       std::unordered_set<std::string>* unresolved) {
    const Scope scope(vars);
    return SubstituteImpl(value, VarScope{scope}, unresolved, 0);
}

namespace {
struct Layer {
    const json::Value* json;
    std::string ns;
};

struct ChildEntry {
    std::string key;
    const json::Value* value;
    std::string ns;
};

class Builder {
  public:
    Builder(UiLibrary& library, BuildReport& report, const Vars& globals, bool deferFactories = false,
            const Vars* screenBindings = nullptr)
        : library(library), report(report), globals(globals), deferFactories(deferFactories),
          screenBindings(screenBindings) {
    }

    std::unique_ptr<Node>
    Build(const std::string& key, const json::Value& overrides, const std::string& ns,
          const Scope& parentVars, const std::string& parentPath, int depth,
          const std::vector<std::pair<std::string, const json::Value*>>* pending = nullptr) {
        if (depth > 64 || report.nodes >= 100000) {
            report.missingControls.insert("template expansion limit: " + key);
            return nullptr;
        }

        std::string resolvedKey = key;
        if (key.contains('$')) {
            const auto value = Sub(json::Value(key), parentVars, &report.unresolvedVariables);
            if (value.IsString() && !value.StringOrEmpty().empty())
                resolvedKey = value.StringOrEmpty();
        }
        std::string ref;
        std::string name = SplitName(resolvedKey, &ref);
        if (!ref.empty() && ref.contains('$')) {
            const json::Value resolved = Sub(json::Value(ref), parentVars, &report.unresolvedVariables);
            ref = resolved.StringOr("");
        }
        if (!ref.empty() && ref[0] == '@')
            ref.erase(0, 1);

        const std::string alternate = std::exchange(altNs, {});
        std::vector<Layer> layers;
        std::string directNs;
        if (!ref.empty()) {
            std::unordered_set<std::string> visited;
            ResolveChain(ref, ns, layers, 0, parentVars, visited, alternate, &directNs);
        }
        layers.push_back({&overrides, ns});

        std::unordered_map<std::string, std::vector<std::pair<std::string, const json::Value*>>> childPatches;
        const auto routePatch = [&](const std::string& rel, const json::Value* patch) {
            const size_t slash = rel.find('/');
            if (slash == std::string::npos) {
                layers.push_back({patch, ns});
                return;
            }
            childPatches[rel.substr(0, slash)].emplace_back(rel.substr(slash + 1), patch);
        };
        if (pending)
            for (const auto& entry : *pending)
                routePatch(entry.first, entry.second);

        std::string defName = name;
        std::string defNs = ns;
        if (!ref.empty()) {
            const size_t dot = ref.rfind('.');
            defName = dot == std::string::npos ? ref : ref.substr(dot + 1);
            if (dot != std::string::npos)
                defNs = ref.substr(0, dot);
            else if (!directNs.empty())
                defNs = directNs;
        }
        // Unqualified names inside this control resolve against the namespace of the reference that
        // created it (the game's rule); the namespace of the file declaring a child is the fallback.
        const std::string ownNs = defNs;
        const auto applyNested = [&](const std::string& lookupNs) {
            const auto* nested = library.Nested(lookupNs);
            if (!nested)
                return;
            const auto found = nested->find(defName);
            if (found == nested->end())
                return;
            for (const auto& entry : found->second) {

                const size_t slash = entry.first.find('/');
                if (slash == std::string::npos)
                    childPatches[entry.first].emplace_back(std::string(), entry.second);
                else
                    childPatches[entry.first.substr(0, slash)].emplace_back(entry.first.substr(slash + 1),
                                                                            entry.second);
            }
        };
        applyNested(ns);
        if (defNs != ns)
            applyNested(defNs);

        std::optional<Scope> ownVars;
        auto writable = [&]() -> Scope& {
            if (!ownVars)
                ownVars.emplace(&parentVars);
            return *ownVars;
        };
        std::unordered_set<std::string> chainDefaults;
        std::vector<json::Value> runtimeConditions;
        for (const Layer& layer : layers) {
            if (!layer.json->IsObject())
                continue;
            for (const auto& member : layer.json->ObjectOrEmpty()) {
                if (member.first.empty() || member.first[0] != '$')
                    continue;
                AssignVariable(writable(), member.first, member.second, &chainDefaults);
            }
            if (const json::Value* conditional = layer.json->Find("variables")) {
                const auto entries =
                    conditional->IsObject() ? json::Value::Array{*conditional} : conditional->ArrayOrEmpty();
                for (const json::Value& entry : entries) {
                    if (!entry.IsObject())
                        continue;
                    bool apply = true;
                    if (const json::Value* requiresJson = entry.Find("requires")) {
                        json::Value condition =
                            Sub(*requiresJson, ownVars ? *ownVars : parentVars, &report.unresolvedVariables);
                        if (condition.IsString() && UsesBindings(condition.StringOrEmpty())) {
                            json::Value result;
                            if (EvaluateScreenCondition(condition.StringOrEmpty(), result)) {
                                apply = Truthy(result);
                            } else {

                                json::Value deferred = json::Value::MakeObject();
                                deferred.Set("requires", condition);
                                for (const auto& [key, value] : entry.ObjectOrEmpty())
                                    if (key.starts_with('$'))
                                        deferred.Set(key,
                                                     Sub(value, ownVars ? *ownVars : parentVars, nullptr));
                                runtimeConditions.push_back(std::move(deferred));
                                continue;
                            }
                        } else if (condition.IsString() && IsExpression(condition.StringOrEmpty())) {
                            ExprEnv env;
                            json::Value result;
                            apply = EvalExpression(condition.StringOrEmpty(), env, result) && Truthy(result);
                        } else {
                            apply = Truthy(condition);
                        }
                    }
                    if (!apply)
                        continue;
                    for (const auto& member : entry.ObjectOrEmpty())
                        if (!member.first.empty() && member.first[0] == '$')
                            AssignVariable(writable(), member.first, member.second, &chainDefaults);
                }
            }
        }
        const Scope& vars = ownVars ? *ownVars : parentVars;

        std::vector<std::pair<const std::string*, const json::Value*>> propRefs;
        std::vector<const json::Value*> bindingList;
        std::vector<ChildEntry> childList;
        std::deque<json::Value> substitutedLists;
        for (const Layer& layer : layers) {
            if (!layer.json->IsObject())
                continue;
            for (const auto& member : layer.json->ObjectOrEmpty()) {
                const std::string& k = member.first;
                if (k.empty() || k[0] == '$' || k == "variables" || k == "modifications" || k == "namespace")
                    continue;
                if (k == "controls") {

                    childList.clear();

                    if (member.second.IsString() && !member.second.StringOrEmpty().empty() &&
                        member.second.StringOrEmpty()[0] == '$')
                        MergeChildren(childList,
                                      substitutedLists.emplace_back(
                                          Sub(member.second, vars, &report.unresolvedVariables)),
                                      layer.ns);
                    else
                        MergeChildren(childList, member.second, layer.ns);
                } else if (k == "bindings") {

                    bindingList.clear();
                    const json::Value* list = &member.second;
                    if (list->IsString() && !list->StringOrEmpty().empty() && list->StringOrEmpty()[0] == '$')
                        list = &substitutedLists.emplace_back(
                            Sub(member.second, vars, &report.unresolvedVariables));
                    if (list->IsArray())
                        for (const json::Value& b : list->ArrayOrEmpty())
                            bindingList.push_back(&b);
                } else {
                    auto existing = std::ranges::find_if(propRefs, [&](const auto& p) {
                        return *p.first == k;
                    });
                    if (existing != propRefs.end())
                        existing->second = &member.second;
                    else
                        propRefs.emplace_back(&k, &member.second);
                }
            }
        }

        if (name.size() > 1 && name[0] == '$') {
            const json::Value resolved = Sub(json::Value(name), ownVars ? *ownVars : parentVars, nullptr);
            if (resolved.IsString() && !resolved.StringOrEmpty().empty() &&
                !resolved.StringOrEmpty().contains('$'))
                name = resolved.StringOrEmpty();
        }
        auto node = std::make_unique<Node>();
        node->name = name;
        node->path = parentPath.empty() ? name : parentPath + "/" + name;
        node->ns = ownNs;
        node->conditionalVariables = std::move(runtimeConditions);
        report.nodes++;

        json::Value substituted = json::Value::MakeObject();
        substituted.As<json::Value::Object>().reserve(propRefs.size());
        for (const auto& [k, v] : propRefs)
            substituted.As<json::Value::Object>().emplace_back(*k,
                                                               Sub(*v, vars, &report.unresolvedVariables));
        if (const json::Value* ignored = substituted.Find("ignored")) {
            json::Value value = *ignored;
            if (value.IsString() && IsExpression(value.StringOrEmpty()) &&
                !UsesBindings(value.StringOrEmpty())) {
                ExprEnv env;
                json::Value result;
                if (EvalExpression(value.StringOrEmpty(), env, result))
                    value = result;
            }
            if (value.IsBool() || value.IsNumber() ||
                (value.IsString() && !IsExpression(value.StringOrEmpty()) && !value.StringOrEmpty().empty() &&
                 value.StringOrEmpty()[0] != '#' && value.StringOrEmpty()[0] != '$')) {
                if (value.IsString())
                    value = json::Value(value.StringOrEmpty() == "true");
                if (Truthy(value))
                    return nullptr;
                substituted.Erase("ignored");
            }
        }
        node->props = std::move(substituted);
        if (const json::Value* type = node->props.Find("type"))
            node->type = type->StringOr("panel");
        else
            node->type = "panel";

        for (const json::Value* b : bindingList) {
            node->bindings.push_back(Sub(*b, vars, &report.unresolvedVariables));
            node->bindingSignatures.push_back(node->bindings.back().Dump());
        }

        for (const ChildEntry& entry : childList) {
            std::vector<std::pair<std::string, const json::Value*>> childPending;
            if (!childPatches.empty())
                if (const auto it = childPatches.find(SplitName(entry.key)); it != childPatches.end())
                    childPending = it->second;
            altNs = entry.ns;
            auto child = Build(entry.key, *entry.value, ownNs, vars, node->path, depth + 1,
                               childPending.empty() ? nullptr : &childPending);
            if (child)
                node->children.push_back(std::move(child));
        }

        for (const auto& entry : childPatches) {
            const bool listed = std::ranges::any_of(childList, [&](const ChildEntry& e) {
                return SplitName(e.key) == entry.first;
            });
            if (listed || entry.second.front().second == nullptr)
                continue;
            auto child = Build(entry.first, *entry.second.front().second, ns, vars, node->path, depth + 1,
                               &entry.second);
            if (child)
                node->children.push_back(std::move(child));
        }

        if (node->type == "grid") {
            if (const json::Value* tmpl = node->props.Find("grid_item_template");
                tmpl && tmpl->IsString() && !tmpl->StringOrEmpty().empty()) {
                std::string base = tmpl->StringOrEmpty();
                if (base[0] == '@')
                    base.erase(0, 1);
                const size_t dot = base.find('.');
                const std::string simple = dot == std::string::npos ? base : base.substr(dot + 1);
                node->gridTemplate =
                    Build(simple + "@" + base, json::Value::MakeObject(), ns, vars, node->path, depth + 1);
            }
        }

        std::unordered_map<std::string, std::shared_ptr<Node>> templates;
        std::unordered_map<std::string, std::shared_ptr<DeferredFactory>> deferredTemplates;
        std::shared_ptr<const Vars> deferredScope;
        const auto addTemplate = [&](const std::string& id, const std::string& key) {
            if (deferFactories) {
                auto& descriptor = deferredTemplates[key];
                if (!descriptor) {
                    descriptor = std::make_shared<DeferredFactory>();
                    descriptor->key = key;
                    descriptor->ns = ns;
                    descriptor->parentPath = node->path;
                    if (!deferredScope)
                        deferredScope = std::make_shared<const Vars>(vars.Flatten());
                    descriptor->vars = deferredScope;
                    descriptor->depth = depth + 1;
                }
                node->factoryControls.push_back({id, {}, descriptor});
                return;
            }
            auto it = templates.find(key);
            if (it == templates.end()) {
                std::shared_ptr<Node> value =
                    Build(key, json::Value::MakeObject(), ns, vars, node->path, depth + 1);
                it = templates.emplace(key, std::move(value)).first;
            }
            if (it->second)
                node->factoryControls.emplace_back(id, it->second);
        };
        const auto parseFactory = [&](const json::Value& factory) {
            if (const auto* ids = factory.Find("control_ids"); ids && ids->IsObject()) {
                for (const auto& [id, value] : ids->ObjectOrEmpty()) {
                    if (!value.IsString() || value.StringOrEmpty().empty())
                        continue;
                    std::string ref;
                    std::string name = SplitName(value.StringOrEmpty(), &ref);
                    if (ref.empty() && !name.empty()) {
                        ref = name;
                        if (const auto dot = name.find('.'); dot != std::string::npos)
                            name = name.substr(dot + 1);
                    }
                    if (name.empty())
                        name = id;
                    addTemplate(id, name + "@" + ref);
                }
            }
            if (const auto* n = factory.Find("control_name");
                n && n->IsString() && !n->StringOrEmpty().empty()) {
                std::string ref = n->StringOrEmpty();
                if (ref[0] == '@')
                    ref.erase(0, 1);
                const auto dot = ref.find('.');
                const auto name = dot == std::string::npos ? ref : ref.substr(dot + 1);
                addTemplate(name, name + "@" + ref);
            }
        };
        if (node->type == "factory")
            parseFactory(node->props);
        if (const auto* factory = node->props.Find("factory"); factory && factory->IsObject())
            parseFactory(*factory);

        for (const auto& child : node->children) {
            if (node->ns != "hud" || node->name != "chat_panel")
                break;
            const json::Value* factory = child->props.Find("factory");
            const json::Value* name = factory && factory->IsObject() ? factory->Find("name") : nullptr;
            if (!name || !name->IsString() || name->StringOrEmpty() != "chat_item_factory")
                continue;
            node->type = "custom";
            node->props.Set("type", json::Value(std::string("custom")));
            node->props.Set("renderer", json::Value(std::string("chat_renderer")));
            json::Value zero = json::Value::MakeArray();
            zero.As<json::Value::Array>() = {json::Value(0), json::Value(0)};
            node->props.Set("size", zero);
            node->props.Set("max_size", zero);
            node->children.clear();
            break;
        }
        node->childBindingOrder = layout::ChildBindingOrder(*node);
        node->propertyBindingOrder = layout::PropertyBindingOrder(*node);
        node->hasBindingPlan = true;
        return node;
    }

  private:
    UiLibrary& library;
    BuildReport& report;
    const Vars& globals;
    bool deferFactories;
    const Vars* screenBindings;
    std::string altNs;

    bool EvaluateScreenCondition(const std::string& expression, json::Value& result) const {
        if (!screenBindings)
            return false;
        bool missing = false;
        ExprEnv env;
        env.binding = [&](const std::string& name, json::Value& out) {
            report.structuralBindings.insert(name);
            if (const auto it = screenBindings->find(name); it != screenBindings->end()) {
                out = it->second;
                return true;
            }
            missing = true;
            return false;
        };
        return EvalExpression(expression, env, result) && !missing;
    }

    json::Value Sub(const json::Value& value, const Scope& vars,
                    std::unordered_set<std::string>* unresolved) const {
        return SubstituteImpl(value, VarScope{vars, &globals}, unresolved, 0);
    }

    static std::string DefaultMark(const std::string& name) {
        return std::string("\x01") + "default:" + name;
    }

    void AssignVariable(Scope& vars, const std::string& rawName, const json::Value& value,
                        std::unordered_set<std::string>* chainDefaults = nullptr) {
        std::string name = rawName;
        bool onlyDefault = false;
        const size_t bar = name.find('|');
        if (bar != std::string::npos) {
            onlyDefault = name.substr(bar + 1) == "default";
            name = name.substr(0, bar);
        }
        if (onlyDefault) {
            const auto* mark = vars.Find(DefaultMark(name));
            const bool explicitValue = vars.Contains(name) && !(mark && mark->BoolOr(false));
            if ((explicitValue || globals.contains(name)) && !(chainDefaults && chainDefaults->count(name)))
                return;
            if (chainDefaults)
                chainDefaults->insert(name);
            vars.Set(DefaultMark(name), json::Value(true));
        } else {
            if (chainDefaults)
                chainDefaults->erase(name);
            // A later explicit value clears an inherited default mark (shadowed, not erased).
            if (const auto* mark = vars.Find(DefaultMark(name)); mark && mark->BoolOr(false))
                vars.Set(DefaultMark(name), json::Value(false));
        }
        if (value.IsString() && value.StringOrEmpty().contains('$')) {
            vars.Set(name, Sub(value, vars, nullptr));
            return;
        }
        vars.Set(name, value);
    }

    void MergeChildren(std::vector<ChildEntry>& list, const json::Value& controls, const std::string& ns) {
        if (!controls.IsArray())
            return;
        for (const json::Value& element : controls.ArrayOrEmpty()) {
            if (!element.IsObject())
                continue;
            for (const auto& member : element.ObjectOrEmpty()) {

                list.push_back({member.first, &member.second, ns});
            }
        }
    }

    void ResolveChain(const std::string& ref, const std::string& currentNs, std::vector<Layer>& out,
                      int depth, const Scope& vars, std::unordered_set<std::string>& visited,
                      const std::string& alternateNs = {}, std::string* resolvedNs = nullptr) {
        if (depth > 64) {
            report.missingControls.insert("inheritance depth limit: " + ref);
            return;
        }
        std::string ns = currentNs;
        std::string name = ref;
        const size_t dot = ref.find('.');
        if (dot != std::string::npos) {
            ns = ref.substr(0, dot);
            name = ref.substr(dot + 1);
        }
        const UiLibrary::Def* def = library.Find(ns, name);
        if (!def && dot == std::string::npos && !alternateNs.empty() && alternateNs != ns)
            def = library.Find(alternateNs, name);
        if (!def && dot == std::string::npos)
            def = library.Find("common", name);
        if (def && resolvedNs)
            *resolvedNs = def->ns;
        if (!def) {
            report.missingControls.insert(ns + "." + name);
            return;
        }
        if (!visited.insert(def->ns + "." + name).second) {
            report.missingControls.insert("cyclic inheritance: " + def->ns + "." + name);
            return;
        }
        std::string parent;
        SplitName(def->key, &parent);
        if (!parent.empty()) {
            if (parent[0] == '@')
                parent.erase(0, 1);
            if (parent.contains('$')) {
                Scope scope(&vars);
                for (const auto& [key, value] : def->json->ObjectOrEmpty())
                    if (key.starts_with('$'))
                        AssignVariable(scope, key, value);
                parent = Sub(json::Value(parent), scope, &report.unresolvedVariables).StringOrEmpty();
            }
            if (!parent.empty() && !parent.contains('$'))
                ResolveChain(parent, def->ns, out, depth + 1, vars, visited);
        }
        out.push_back({def->json, def->ns});
    }
};
}

std::unique_ptr<Node> BuildTree(UiLibrary& library, const std::string& reference, const Vars& rootVars,
                                BuildReport& report, bool deferFactories, const Vars* screenBindings) {
    Builder builder(library, report, library.GlobalVariables(), deferFactories, screenBindings);
    const size_t dot = reference.find('.');
    const std::string ns = dot == std::string::npos ? "" : reference.substr(0, dot);
    const std::string name = dot == std::string::npos ? reference : reference.substr(dot + 1);
    const Scope vars(rootVars);
    return builder.Build(name + "@" + reference, json::Value::MakeObject(), ns, vars, {}, 0);
}

std::shared_ptr<Node> CompileFactory(UiLibrary& library, DeferredFactory& factory, BuildReport& report) {
    if (!factory.attempted) {
        factory.attempted = true;
        Builder builder(library, report, library.GlobalVariables(), true);
        static const Vars none;
        const Scope scope(factory.vars ? *factory.vars : none);
        factory.compiled = builder.Build(factory.key, json::Value::MakeObject(), factory.ns, scope,
                                         factory.parentPath, factory.depth);
        factory.vars.reset();
    }
    return factory.compiled;
}
}
