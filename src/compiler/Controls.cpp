#include "jsonui/detail/FastHash.hpp"
#include "jsonui/detail/JsonUi.hpp"
#include "jsonui/detail/UiExpr.hpp"
#include "jsonui/detail/UiReference.hpp"
#include "jsonui/detail/layout/BindingOrder.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <map>
#include <optional>
#include <span>
#include <utility>

namespace jsonui::engine {
using reference::SplitName;

namespace {
constexpr std::array<std::string_view, 24> controlTypes{
    "button", "collection_panel", "custom", "dropdown", "edit_box", "factory", "grid",
    "grid_page_indicator", "image", "image_cycler", "input_panel", "label", "label_cycler",
    "panel", "screen", "scrollbar_box", "scroll_track", "scroll_view", "selection_wheel", "slider",
    "slider_box", "stack_panel", "toggle", "tooltip_trigger",
};

bool IsNameChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

// Packs join words with these. Such a name counts as a whole only when it is defined.
bool IsNameJoiner(char c) {
    return c == '-' || c == ':';
}

// Expression strings have no escape sequences, so a value is quoted with whichever quote it does not
// contain; text containing both kinds becomes a parenthesized concatenation of safe pieces.
bool IsVariableName(std::string_view text) {
    return text.size() > 1 && text.front() == '$' && std::all_of(text.begin() + 1, text.end(), [](char c) {
               return IsNameChar(c) || IsNameJoiner(c);
           });
}

std::string TemplateKey(std::string_view reference) {
    if (reference.contains('@'))
        return std::string(reference);
    const auto dot = reference.find('.');
    const auto name = dot == reference.npos ? reference : reference.substr(dot + 1);
    return std::string(name) + "@" + std::string(reference);
}

std::string QualifiedTemplateKey(std::string_view reference, const std::string& currentNamespace) {
    auto key = TemplateKey(reference);
    const auto at = key.find('@');
    if (at != key.npos && !std::string_view(key).substr(at + 1).contains('.') && !currentNamespace.empty())
        key.insert(at + 1, currentNamespace + ".");
    return key;
}

// "(...)" whose outer parentheses enclose the whole text and that parses as an expression.
bool IsParenthesizedExpression(const std::string& text) {
    if (text.size() < 2 || text.front() != '(' || text.back() != ')' || !IsExpression(text))
        return false;
    int depth = 0;
    char quote = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quote) {
            if (c == '\\' && i + 1 < text.size())
                ++i;
            else if (c == quote)
                quote = 0;
            continue;
        }
        if (c == '\'' || c == '"')
            quote = c;
        else if (c == '(')
            ++depth;
        else if (c == ')' && --depth == 0 && i + 1 != text.size())
            return false; // "(a) + (b)": the first group closes early
    }
    return depth == 0 && !quote;
}

std::string Literal(const json::Value& v, bool expression) {
    switch (v.GetType()) {
    case json::Value::Type::Bool:
        return v.BoolOr() ? "true" : "false";
    case json::Value::Type::Number:
        return expression ? ExpressionNumberLiteral(v) : v.Dump();

    case json::Value::Type::String: {
        if (!expression || (!v.IsLiteralString() && v.StringOrEmpty().size() > 1 && v.StringOrEmpty()[0] == '#'))
            return v.StringOrEmpty();
        // A variable holding an expression is spliced in as that expression, as Bedrock substitutes
        // the variable's text: "$marker": "('%.4s' * $title)" in "($marker = '@@@1')" compares the
        // title's first four characters. Quoting it compared the expression's source text instead.
        if (!v.IsLiteralString() && IsParenthesizedExpression(v.StringOrEmpty()))
            return v.StringOrEmpty();
        std::string quoted = "'";
        for (const char c : v.StringOrEmpty()) {
            if (c == '\\' || c == '\'')
                quoted += '\\';
            quoted += c;
        }
        quoted += '\'';
        return quoted;
    }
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

    const json::Value* Find(const std::string& name) const {
        return Lookup(name).value;
    }

    // Copy the nearest binding for each variable. References can point into a
    // temporary substituted list, and a default must remain overridable.
    void Snapshot(PageScope& page) const {
        for (auto* s = this; s; s = s->parent_) {
            for (const auto& [key, variable] : s->own_)
                if (page.values.try_emplace(key, *variable.value).second && variable.isDefault)
                    page.defaults.insert(key);
            if (s->base_)
                for (const auto& [key, value] : *s->base_)
                    page.values.try_emplace(key, value);
        }
    }

    // A boundary scope records just the inherited values read while a
    // template expands, including misses and default checks.
    std::unordered_set<std::string>* reads = nullptr;

    // Set by an assignment that was not a "|default" one, or passed in by the caller.
    bool IsExplicit(const std::string& name) const {
        const auto found = Lookup(name);
        return found.value && !found.isDefault;
    }

    // The value must outlive the scope.
    void Refer(const std::string& name, const json::Value& value, bool isDefault) {
        names_ |= std::uint64_t{1} << (detail::fast_string_hash{}(name) & 63);
        auto& variable = own_[name];
        variable.value = &value;
        variable.isDefault = isDefault;
    }

    void Set(const std::string& name, json::Value value, bool isDefault) {
        names_ |= std::uint64_t{1} << (detail::fast_string_hash{}(name) & 63);
        auto& variable = own_[name];
        variable.owned = std::move(value);
        variable.value = &variable.owned;
        variable.isDefault = isDefault;
    }

  private:
    struct Found {
        const json::Value* value = nullptr;
        bool isDefault = false;
    };

    struct Variable : Found {
        json::Value owned;
    };

    Found Lookup(const std::string& name) const {
        const detail::hashed_view key(name); // hashed once for the whole chain
        const auto bit = std::uint64_t{1} << (key.hash & 63);
        for (const Scope* s = this; s; s = s->parent_) {
            if (s->reads)
                s->reads->insert(name);
            if (s->names_ & bit)
                if (const auto it = s->own_.find(key); it != s->own_.end())
                    return it->second;
            if (s->base_)
                if (const auto it = s->base_->find(name); it != s->base_->end())
                    return {&it->second};
        }
        return {};
    }
    struct Hash {
        using is_transparent = void;
        std::size_t operator()(std::string_view v) const noexcept {
            return detail::fast_string_hash{}(v);
        }
        std::size_t operator()(const detail::hashed_view& v) const noexcept {
            return v.hash;
        }
    };

    std::unordered_map<std::string, Variable, Hash, detail::hashed_view_equal> own_;
    // Reject misses through deeply nested templates without probing each map.
    // Collisions still use the full variable name.
    std::uint64_t names_ = 0;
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

struct LookupScope {
    const VarLookup& lookup;
    const json::Value* Find(const std::string& name) const {
        return lookup(name);
    }
};

template <class Vs>
json::Value SubstituteImpl(const json::Value& value, const Vs& vars,
                           std::unordered_set<std::string>* unresolved, int depth) {
    if (depth > 16 || value.IsLiteralString())
        return value;
    switch (value.GetType()) {
    case json::Value::Type::String: {
        const std::string& s = value.StringOrEmpty();
        if (!s.contains('$'))
            return value;
        if (IsVariableName(s)) {
            if (const auto* found = vars.Find(s)) {
                if (const auto* marker = found->Find("__string"); marker && marker->BoolOr(false)) {
                    const auto* payload = found->Find("value");
                    if (!payload || payload->IsNull())
                        return value;
                    const auto* raw = found->Find("__rawtext");
                    auto result = *payload;
                    if (!raw || !raw->BoolOr(false)) {
                        for (int i = depth; i < 16 && result.IsString() && IsExpression(result.StringOrEmpty()); ++i) {
                            const auto expression = SubstituteImpl(result, vars, unresolved, i + 1);
                            if (!EvalExpression(expression.StringOrEmpty(), {}, result) || result.IsNull())
                                return value;
                        }
                    }
                    if (result.IsString())
                        return json::Value::MakeLiteralString(std::move(result.template As<std::string>()));
                    return result;
                }
                return SubstituteImpl(*found, vars, unresolved, depth + 1);
            }
            if (std::ranges::none_of(s, IsNameJoiner)) {
                if (unresolved)
                    unresolved->insert(s);
                return value;
            }
        }
        const bool expression = IsExpression(s);
        std::string out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size();) {
            if (expression && (s[i] == '\'' || s[i] == '"')) {
                const char quote = s[i];
                const auto start = i++;
                while (i < s.size()) {
                    const char c = s[i++];
                    if (c == quote)
                        break;
                    if (c == '\\' && i < s.size() && (s[i] == quote || s[i] == '\\'))
                        ++i;
                }
                out.append(s, start, i - start);
                continue;
            }
            if (s[i] != '$') {
                const auto start = i++;
                while (i < s.size() && s[i] != '$' && !(expression && (s[i] == '\'' || s[i] == '"')))
                    ++i;
                out.append(s, start, i - start);
                continue;
            }
            size_t j = i + 1;
            while (j < s.size() && IsNameChar(s[j]))
                j++;
            const json::Value* found = nullptr;
            if (j < s.size() && IsNameJoiner(s[j])) {
                size_t end = j + 1;
                while (end < s.size() && (IsNameChar(s[end]) || IsNameJoiner(s[end])))
                    ++end;
                found = vars.Find(s.substr(i, end - i));
                if (found)
                    j = end;
            }
            const std::string name = s.substr(i, j - i);
            if (!found && name.size() > 1)
                found = vars.Find(name);
            if (found) {
                out += Literal(SubstituteImpl(*found, vars, unresolved, depth + 1), expression);
            } else {
                if (unresolved && name.size() > 1)
                    unresolved->insert(name);
                out += name;
            }
            i = j;
        }
        return json::Value(std::move(out));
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
        out.As<json::Value::Object>().reserve(value.ObjectOrEmpty().size());
        for (const auto& member : value.ObjectOrEmpty()) {
            if (!member.first.empty() && member.first[0] == '$') {
                out.As<json::Value::Object>().emplace_back(member.first, member.second);
                continue;
            }
            if (member.first == "factory_variables") {
                const auto* list = &member.second;
                for (int level = 0; level < 16 && list && list->IsString() &&
                     list->StringOrEmpty().starts_with('$'); ++level)
                    list = vars.Find(list->StringOrEmpty());
                out.Set(member.first, list ? *list : json::Value());
            } else {
                out.As<json::Value::Object>().emplace_back(
                    member.first, SubstituteImpl(member.second, vars, unresolved, depth));
            }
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

json::Value Substitute(const json::Value& value, const VarLookup& lookup) {
    return SubstituteImpl(value, LookupScope{lookup}, nullptr, 0);
}

namespace {
struct ChildEntry {
    const std::string* key;
    const json::Value* value;
};

class Builder {
  public:
    Builder(UiLibrary& library, BuildReport& report, const Vars& globals, bool deferFactories = false,
            const Vars* screenBindings = nullptr)
        : library(library), report(report), globals(globals), deferFactories(deferFactories),
          screenBindings(screenBindings) {
    }

    std::unique_ptr<Node> BuildDefinition(const std::string& key, const std::string& ns, const Vars& vars,
                                          const std::string& parentPath, int depth) {
        templateNamespace = ns;
        const Scope scope(vars);
        return BuildTemplate(key, scope, parentPath, depth);
    }

    std::unique_ptr<Node> BuildPage(const DeferredFactory& page) {
        buildingPage = true;
        templateNamespace = page.page->templateNamespace;
        Scope scope(page.page->values);
        for (const auto& key : page.page->defaults)
            scope.Refer(key, page.page->values.at(key), true);
        return Build(page.key, page.page->overrides, page.ns, scope, page.parentPath, page.depth);
    }

    std::unique_ptr<Node>
    Build(const std::string& key, const json::Value& overrides, const std::string& ns, const Scope& parentVars,
          const std::string& parentPath, int depth,
          const std::vector<std::pair<std::string, const json::Value*>>* pending = nullptr,
          bool updateTemplateNamespace = false) {
        if (depth > 64 || report.nodes >= 100000) {
            report.missingControls.insert("template expansion limit: " + key);
            return nullptr;
        }

        if (!recording && !pending && !updateTemplateNamespace &&
            (key.ends_with("@eggwars_shop.eggwars_shop_buy_button_can_afford") ||
             key.ends_with("@eggwars_shop.eggwars_shop_buy_button_cannot_afford") ||
             key.ends_with("@cubecraft_game_selector.join_button") ||
             key.ends_with("@cubecraft_game_selector.favourite_button")))
            return Repeat(key, overrides, ns, parentVars, parentPath, depth);

        std::string resolvedKey = key;
        // Older packs replace the scrolling panel's children directly.
        // Newer common controls moved the default into scrolling_panel_base,
        // which that override bypasses. Preserve explicit pack names.
        if (key.starts_with("$scroll_view_name@cubecraft_scroll.") &&
            !parentVars.Find("$scroll_view_name") && !globals.contains("$scroll_view_name"))
            resolvedKey.replace(0, sizeof("$scroll_view_name") - 1, "scroll_view");
        else if (key.contains('$')) {
            const auto value = Sub(json::Value(key), parentVars, &report.unresolvedVariables);
            if (value.IsString() && !value.StringOrEmpty().empty())
                resolvedKey = value.StringOrEmpty();
        }
        std::string ref;
        std::string name = SplitName(resolvedKey, &ref);
        if (IsParenthesizedExpression(name)) {
            json::Value computed;
            if (EvalExpression(name, {}, computed) && computed.IsString())
                name = computed.StringOrEmpty();
        }
        if (name.empty())
            name = "{ui_control}";
        if (!ref.empty() && ref.contains('$')) {
            const json::Value resolved = Sub(json::Value(ref), parentVars, &report.unresolvedVariables);
            ref = resolved.StringOr("");
        }
        if (!ref.empty() && ref[0] == '@')
            ref.erase(0, 1);

        std::vector<const json::Value*> layers;
        if (!ref.empty()) {
            std::vector<const UiLibrary::Def*> visited;
            ResolveChain(ref, ns, layers, 0, parentVars, visited);
            if (layers.empty() && !overrides.Find("type"))
                return nullptr;
        }
        layers.push_back(&overrides);

        std::unordered_map<std::string, std::vector<std::pair<std::string, const json::Value*>>> childPatches;
        const auto routePatch = [&](const std::string& rel, const json::Value* patch) {
            if (rel.empty()) {
                layers.push_back(patch);
                return;
            }
            const size_t slash = rel.find('/');
            childPatches[rel.substr(0, slash)].emplace_back(
                slash == std::string::npos ? std::string() : rel.substr(slash + 1), patch);
        };
        if (pending)
            for (const auto& entry : *pending)
                routePatch(entry.first, entry.second);

        std::string defName = name;
        std::string defNs = ns;
        if (!ref.empty()) {
            const size_t dot = ref.rfind('.');
            defName = dot == std::string::npos ? ref : ref.substr(dot + 1);
            if (dot != std::string::npos && dot != 0)
                defNs = ref.substr(0, dot);
        }
        // The instantiated definition supplies the default namespace for inherited children.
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
        applyNested(defNs);

        std::optional<Scope> ownVars;
        auto writable = [&]() -> Scope& {
            if (!ownVars)
                ownVars.emplace(&parentVars);
            return *ownVars;
        };
        std::unordered_set<std::string> chainDefaults;
        std::vector<json::Value> runtimeConditions;
        std::size_t propCount = 0;
        bool dependent = false, needsRefresh = false;
        // The most derived block wins, and it reads the variables of every layer.
        const json::Value* conditional = nullptr;
        for (const json::Value* layer : layers) {
            if (!layer->IsObject())
                continue;
            const bool earlierDependency = dependent;
            propCount += layer->ObjectOrEmpty().size();
            for (const auto& member : layer->ObjectOrEmpty()) {
                if (member.first.empty() || member.first[0] != '$')
                    continue;
                // Only a later layer can invalidate an earlier assignment.
                needsRefresh |= earlierDependency && !member.second.IsNull();
                dependent |= member.second.IsString() && member.second.StringOrEmpty().contains('$');
                AssignVariable(writable(), member.first, member.second, &chainDefaults);
            }
            if (const json::Value* own = layer->Find("variables"); own && !own->IsNull())
                conditional = own;
        }
        if (needsRefresh)
            RefreshDependents(layers, writable, chainDefaults);
        if (conditional) {
            const auto entries = conditional->IsObject()
                                     ? std::span<const json::Value>(conditional, 1)
                                     : std::span<const json::Value>(conditional->ArrayOrEmpty());
            for (const json::Value& entry : entries) {
                if (!entry.IsObject())
                    continue;
                bool apply = true;
                if (const json::Value* requiresJson = entry.Find("requires")) {
                    json::Value condition = SubCondition(*requiresJson, ownVars ? *ownVars : parentVars);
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
        const Scope& vars = ownVars ? *ownVars : parentVars;

        std::vector<std::pair<const std::string*, const json::Value*>> propRefs;
        propRefs.reserve(propCount);
        std::vector<const json::Value*> bindingList;
        std::vector<ChildEntry> childList;
        // Each layer replaces the previous list. Keep only the two active
        // substitutions alive while child entries and bindings borrow them.
        json::Value substitutedChildren, substitutedBindings;
        for (const json::Value* layer : layers) {
            if (!layer->IsObject())
                continue;
            for (const auto& member : layer->ObjectOrEmpty()) {
                const std::string& k = member.first;
                if (k.empty() || k[0] == '$' || k == "variables" || k == "modifications" || k == "namespace")
                    continue;
                if (k == "controls") {

                    childList.clear();

                    if (member.second.IsString() && !member.second.StringOrEmpty().empty() &&
                        member.second.StringOrEmpty()[0] == '$') {
                        substitutedChildren = Sub(member.second, vars, &report.unresolvedVariables);
                        MergeChildren(childList, substitutedChildren);
                    } else
                        MergeChildren(childList, member.second);
                } else if (k == "bindings") {

                    bindingList.clear();
                    const json::Value* list = &member.second;
                    if (list->IsString() && !list->StringOrEmpty().empty() &&
                        list->StringOrEmpty()[0] == '$') {
                        substitutedBindings = Sub(member.second, vars, &report.unresolvedVariables);
                        list = &substitutedBindings;
                    }
                    if (list->IsArray()) {
                        bindingList.reserve(list->ArrayOrEmpty().size());
                        for (const json::Value& b : list->ArrayOrEmpty())
                            bindingList.push_back(&b);
                    }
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
        const json::Value* packedTexture = nullptr;
        std::size_t texturePriority = 0;
        for (const auto& [k, v] : propRefs) {
            if (k->starts_with(reference::packedTexturePrefix)) {
                const auto priorityText = std::string_view(*k).substr(reference::packedTexturePrefix.size());
                std::size_t priority = 0;
                const auto result = std::from_chars(priorityText.data(), priorityText.data() + priorityText.size(),
                                                    priority);
                if (result.ec == std::errc{} && result.ptr == priorityText.data() + priorityText.size() &&
                    priority > texturePriority) {
                    texturePriority = priority;
                    packedTexture = v;
                }
                continue;
            }
            auto resolved = *k == "state_controls" ? *v : Sub(*v, vars, &report.unresolvedVariables);
            substituted.As<json::Value::Object>().emplace_back(*k, std::move(resolved));
        }
        const auto* type = substituted.Find("type");
        const auto* renderer = substituted.Find("renderer");
        const auto kind = type ? type->StringOrEmpty() : std::string();
        const bool usesSpriteTexture = kind == "image" || kind == "image_cycler" ||
            (kind == "custom" && renderer && renderer->StringOrEmpty() == "panorama_renderer");
        if (usesSpriteTexture && packedTexture && (substituted.Find("uv") || substituted.Find("uv_size")))
            substituted.Set("texture", Sub(*packedTexture, vars, &report.unresolvedVariables));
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
        if (const auto* declaredType = node->props.Find("type")) {
            node->type = declaredType->StringOrEmpty();
            if (std::ranges::find(controlTypes, node->type) == controlTypes.end()) {
                report.invalidControls.insert(ns + "." + node->path + ": invalid control type " +
                                              declaredType->Dump());
                return nullptr;
            }
        } else {
            node->type = "panel";
        }

        if (auto* states = node->props.Find("state_controls"))
            *states = node->type == "selection_wheel" ? WheelStates(*states, vars)
                                                      : Sub(*states, vars, &report.unresolvedVariables);
        node->bindings.reserve(bindingList.size());
        node->bindingSignatures.reserve(bindingList.size());
        for (const json::Value* b : bindingList) {
            node->bindings.push_back(Sub(*b, vars, &report.unresolvedVariables));
            // Legacy shop packs omit the last ')' on the red price button.
            // Repair only that known predicate, leaving arbitrary syntax
            // errors to the normal strict expression parser.
            if (ref == "eggwars_shop.eggwars_shop_buy_button_cannot_afford") {
                auto& binding = node->bindings.back();
                auto* expr = binding.Find("source_property_name");
                const auto* target = binding.Find("target_property_name");
                if (target && target->StringOrEmpty() == "#visible" && expr &&
                    expr->StringOrEmpty() == "((not (#hover_text = '')) and (#inventory_stack_count = '')")
                    *expr = json::Value(expr->StringOrEmpty() + ")");
            }
            node->bindingSignatures.push_back(node->bindings.back().Dump());
        }

        if (updateTemplateNamespace)
            templateNamespace = defNs;
        std::string gridTemplateKey;
        if (node->type == "grid" || node->type == "grid_page_indicator") {
            if (const json::Value* tmpl = node->props.Find("grid_item_template");
                tmpl && tmpl->IsString() && !tmpl->StringOrEmpty().empty()) {
                gridTemplateKey = QualifiedTemplateKey(tmpl->StringOrEmpty(), templateNamespace);
                node->gridTemplate = BuildTemplate(gridTemplateKey, vars, node->path, depth + 1);
            }
        }

        // The shop tabs and selector rows contain independent controls.
        // Keep the visibility subscriptions live. Postpone row expansion
        // until the first selection or until a form supplies that row.
        if (deferFactories && !buildingPage && !pending && childPatches.empty() &&
            !childList.empty() && !node->gridTemplate && !node->props.Find("factory") &&
            node->conditionalVariables.empty() && IndependentPage(ref, overrides, *node)) {
            auto page = std::make_shared<DeferredFactory>();
            page->key = resolvedKey;
            page->ns = ns;
            page->parentPath = parentPath;
            page->depth = depth;
            auto inputs = std::make_shared<PageScope>();
            inputs->templateNamespace = templateNamespace;
            inputs->overrides = overrides;
            parentVars.Snapshot(*inputs);
            page->page = std::move(inputs);
            node->pageBody = std::move(page);
            childList.clear();
        }

        node->children.reserve(childList.size());
        for (const ChildEntry& entry : childList) {
            std::vector<std::pair<std::string, const json::Value*>> childPending;
            if (!childPatches.empty())
                if (const auto it = childPatches.find(SplitName(*entry.key)); it != childPatches.end())
                    childPending = it->second;
            auto child = Build(*entry.key, *entry.value, ownNs, vars, node->path, depth + 1,
                               childPending.empty() ? nullptr : &childPending);
            if (child)
                node->children.push_back(std::move(child));
        }

        for (const auto& entry : childPatches) {
            const bool listed = std::ranges::any_of(childList, [&](const ChildEntry& e) {
                return SplitName(*e.key) == entry.first;
            });
            if (listed || entry.second.front().second == nullptr)
                continue;
            auto child = Build(entry.first, *entry.second.front().second, ns, vars, node->path, depth + 1,
                               &entry.second);
            if (child)
                node->children.push_back(std::move(child));
        }

        std::unordered_map<std::string, std::shared_ptr<Node>> templates;
        std::unordered_map<std::string, std::shared_ptr<DeferredFactory>> deferredTemplates;
        const auto addTemplate = [&](const std::string& id, const std::string& reference) {
            if (reference.empty() || reference.ends_with('@'))
                return;
            const auto key = TemplateKey(reference);
            if (deferFactories) {
                auto& descriptor = deferredTemplates[key];
                if (!descriptor) {
                    descriptor = std::make_shared<DeferredFactory>();
                    descriptor->key = key;
                    descriptor->ns = ns;
                    descriptor->parentPath = node->path;
                    descriptor->vars = node->factoryVariables;
                    descriptor->depth = depth + 1;
                }
                node->factoryControls.push_back({id, {}, descriptor});
                return;
            }
            auto [entry, added] = templates.try_emplace(key);
            if (added)
                entry->second = BuildTemplate(key, Scope(*node->factoryVariables), node->path, depth + 1);
            if (entry->second)
                node->factoryControls.emplace_back(id, entry->second);
        };
        if (const auto* factory = FactoryConfig(node->props, node->type)) {
            const auto* name = factory->Find("control_name");
            const auto* ids = factory->Find("control_ids");
            if (name && name->IsString() && !name->StringOrEmpty().empty() &&
                !name->StringOrEmpty().ends_with('@')) {
                const auto key = QualifiedTemplateKey(name->StringOrEmpty(), templateNamespace);
                const auto* collection = node->props.Find("collection_name");
                // A collection grid already instantiates each row from its template.
                const bool repeatsGridTemplate = node->type == "grid" && node->gridTemplate &&
                                                 collection && !collection->StringOrEmpty().empty() &&
                                                 key == gridTemplateKey;
                if (!repeatsGridTemplate) {
                    if (auto prototype = BuildTemplate(key, vars, node->path, depth + 1))
                        node->factoryControls.emplace_back(std::string(), std::move(prototype));
                }
            } else if (ids && ids->IsObject()) {
                auto copied = std::make_shared<Vars>();
                if (const auto* names = factory->Find("factory_variables"); names && names->IsArray()) {
                    const VarScope scope{vars, &globals};
                    for (const auto& variable : names->ArrayOrEmpty())
                        if (variable.IsString() && variable.StringOrEmpty().starts_with('$') &&
                            scope.Find(variable.StringOrEmpty()))
                            copied->insert_or_assign(variable.StringOrEmpty(), Sub(variable, vars, nullptr));
                }
                node->factoryVariables = std::move(copied);
                node->factoryControls.reserve(ids->ObjectOrEmpty().size());
                if (deferFactories && ids->ObjectOrEmpty().size() > 1)
                    deferredTemplates.reserve(ids->ObjectOrEmpty().size());
                for (const auto& [id, value] : ids->ObjectOrEmpty())
                    if (value.IsString())
                        addTemplate(id, value.StringOrEmpty());
            }
        }

        // Zeqa's nested title selectors all publish a constant row even
        // when disabled. Their generated entries are private to the route.
        if (ref == "server_form.zeqa_form_factory_template" && node->type == "collection_panel" &&
            node->factoryControls.size() == 1 && node->factoryControls.front().first == "_zeqa_" &&
            node->bindings.size() == 6 && node->children.empty()) {
            const auto gate = [&](size_t index, const char* property) {
                const auto& binding = node->bindings[index];
                const auto* source = binding.Find("source_property_name");
                const auto* target = binding.Find("target_property_name");
                return source && source->StringOrEmpty() == "(#zq and #zq_c)" &&
                       target && target->StringOrEmpty() == property;
            };
            node->deferDisabledPanel = gate(3, "#enabled") && gate(4, "#visible");
        }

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
        node->childBindingOrder = layout::ChildBindingOrder(*node, branchReferences);
        node->propertyBindingOrder = layout::PropertyBindingOrder(*node);
        node->hasBindingPlan = true;
        return node;
    }

  private:
    UiLibrary& library;
    BuildReport& report;
    const Vars& globals;
    bool deferFactories;
    bool buildingPage = false;
    const Vars* screenBindings;
    std::string templateNamespace;
    layout::BranchReferences branchReferences;

    // A repeated button may depend on any ancestor. Only reuse a plan
    // when every inherited lookup, including absent names, still matches.
    // Never share mutable plans between instances or between screens.
    struct Prototype {
        struct Input {
            std::string key;
            std::optional<json::Value> value;
            bool explicitValue;
        };
        std::vector<Input> inputs;
        std::unique_ptr<Node> tree;
        layout::ViewReferences references;
        std::string ns, before, after;
        int depth;
        size_t count;
        json::Value overrides;

        bool Matches(const Scope& scope) const {
            for (const auto& input : inputs) {
                auto* value = scope.Find(input.key);
                if (bool(value) != bool(input.value) ||
                    (value && (*input.value != *value || scope.IsExplicit(input.key) != input.explicitValue)))
                    return false;
            }
            return true;
        }
    };
    std::unordered_map<std::string, std::vector<Prototype>> prototypes;
    bool recording = false;

    static std::unique_ptr<Node> CopyPlan(const Node& from, const std::string& parent) {
        if (from.pageBody || !from.factoryControls.empty() || from.factoryVariables)
            return {};
        auto node = std::make_unique<Node>();
        node->name = from.name;
        node->path = parent.empty() ? from.name : parent + "/" + from.name;
        node->ns = from.ns;
        node->type = from.type;
        node->props = from.props;
        node->bindings = from.bindings;
        node->bindingSignatures = from.bindingSignatures;
        node->conditionalVariables = from.conditionalVariables;
        node->hasBindingPlan = from.hasBindingPlan;
        node->deferDisabledPanel = from.deferDisabledPanel;
        node->deferHidden = from.deferHidden;
        node->childBindingOrder = from.childBindingOrder;
        node->propertyBindingOrder = from.propertyBindingOrder;
        node->children.reserve(from.children.size());
        for (auto& child : from.children)
            if (!node->children.emplace_back(CopyPlan(*child, node->path)))
                return {};
        if (from.gridTemplate && !(node->gridTemplate = CopyPlan(*from.gridTemplate, node->path)))
            return {};
        return node;
    }

    std::unique_ptr<Node> Repeat(const std::string& key, const json::Value& overrides,
                                 const std::string& ns, const Scope& parent, const std::string& path,
                                 int depth) {
        auto& bucket = prototypes[key];
        for (const auto& prototype : bucket) {
            if (depth != prototype.depth || ns != prototype.ns || templateNamespace != prototype.before ||
                report.nodes + prototype.count >= 100000 || prototype.overrides != overrides ||
                !prototype.Matches(parent))
                continue;
            auto result = CopyPlan(*prototype.tree, path);
            branchReferences.insert_or_assign(result.get(), prototype.references);
            templateNamespace = prototype.after;
            report.nodes += prototype.count;
            return result;
        }
        const auto start = report.nodes;
        const auto before = templateNamespace;
        Scope boundary(&parent);
        std::unordered_set<std::string> reads;
        if (bucket.size() < 4)
            boundary.reads = &reads;
        recording = true;
        auto built = Build(key, overrides, ns, boundary, path, depth);
        recording = false;
        if (built && boundary.reads && report.nodes < 100000 && report.invalidControls.empty() &&
            report.missingControls.empty() && report.nodes - start <= 256) {
            Prototype prototype;
            prototype.tree = CopyPlan(*built, {});
            if (!prototype.tree)
                return built;
            prototype.depth = depth;
            prototype.count = report.nodes - start;
            prototype.before = before;
            prototype.after = templateNamespace;
            prototype.overrides = overrides;
            prototype.ns = ns;
            if (auto it = branchReferences.find(built.get()); it != branchReferences.end())
                prototype.references = it->second;
            for (const auto& name : reads) {
                auto* value = parent.Find(name);
                prototype.inputs.push_back({name, value ? std::optional(*value) : std::nullopt,
                                            parent.IsExplicit(name)});
            }
            bucket.push_back(std::move(prototype));
        }
        return built;
    }

    static bool IndependentPage(const std::string& ref, const json::Value& overrides, const Node& node) {
        if (node.bindings.empty())
            return false;
        const auto field = [](const json::Value& binding, const char* key) -> std::string_view {
            const auto* value = binding.Find(key);
            return value ? std::string_view(value->StringOrEmpty()) : std::string_view{};
        };
        const auto& gate = node.bindings.back();
        if (field(gate, "binding_type") != "view" || field(gate, "target_property_name") != "#visible")
            return false;
        // Settings pages are selected by buttons in a separate navigation
        // panel. A disabled or absent selector leaves its page unopened.
        if ((node.ns == "general_section" || node.ns == "controls_section") &&
            node.name.ends_with("_section") && node.path.contains("/general_and_controls_sections/") &&
            node.bindings.size() == 1 && field(gate, "source_property_name") == "#toggle_state" &&
            field(gate, "source_control_name").ends_with("_button_toggle")) {
            const auto* visible = overrides.Find("visible");
            return visible && !visible->BoolOr(true) && overrides.ObjectOrEmpty().size() <= 2 &&
                   (overrides.ObjectOrEmpty().size() == 1 || overrides.Find("ignored"));
        }
        if (ref == "cubecraft_game_selector.game_row" && node.bindings.size() == 2) {
            const auto& text = node.bindings.front();
            return field(text, "binding_type") == "collection" &&
                   field(text, "binding_collection_name") == "form_buttons" &&
                   field(text, "binding_name") == "#form_button_text" &&
                   field(text, "binding_name_override") == "#row_text" &&
                   field(gate, "source_property_name") == "(not (#row_text = ''))" &&
                   overrides.ObjectOrEmpty().size() == 1 && overrides.Find("collection_index");
        }
        // Tab one is the pack's initial selection. Include it in the tree
        // that Perlin compiles and scans for textures on its chest worker.
        return node.ns == "eggwars_shop" && node.name != "tab_1_shop_content" &&
               node.name.starts_with("tab_") &&
               node.name.ends_with("_shop_content") && ref == node.ns + "." + node.name &&
               overrides.ObjectOrEmpty().empty() && node.bindings.size() == 1 &&
               field(gate, "source_property_name") == "#toggle_state" &&
               field(gate, "source_control_name").starts_with("eggwars_shop_tab_");
    }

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

    json::Value SubCondition(const json::Value& value, const Scope& vars) const {
        // A requires clause can group just one operand, e.g. "($title = 'Menu') and $desktop_screen".
        // Group the whole condition before substitution so string variables stay quoted.
        const auto& text = value.StringOrEmpty();
        if (!value.IsLiteralString() && text.contains('(') && !IsExpression(text) && CompileExpression(text))
            return Sub(json::Value("(" + text + ")"), vars, &report.unresolvedVariables);
        return Sub(value, vars, &report.unresolvedVariables);
    }

    void AssignVariable(Scope& vars, const std::string& rawName, const json::Value& value,
                        std::unordered_set<std::string>* chainDefaults = nullptr) {
        const size_t bar = rawName.find('|');
        const bool onlyDefault =
            bar != std::string::npos && std::string_view(rawName).substr(bar + 1) == "default";
        const std::string stripped = rawName.substr(0, bar == std::string::npos ? 0 : bar);
        const std::string& name = bar == std::string::npos ? rawName : stripped;
        if (onlyDefault) {
            if ((vars.IsExplicit(name) || globals.contains(name)) &&
                !(chainDefaults && chainDefaults->contains(name)))
                return;
            if (chainDefaults)
                chainDefaults->insert(name);
        } else if (chainDefaults && !chainDefaults->empty()) {
            chainDefaults->erase(name);
        }
        if (value.IsString() && value.StringOrEmpty().contains('$'))
            vars.Set(name, Sub(value, vars, nullptr), onlyDefault);
        else
            vars.Refer(name, value, onlyDefault);
    }

    static bool Mentions(std::string_view text, std::string_view variable) {
        for (auto at = text.find(variable); at != std::string_view::npos; at = text.find(variable, at + 1)) {
            const auto end = at + variable.size();
            if (end == text.size() || (!std::isalnum(static_cast<unsigned char>(text[end])) && text[end] != '_' &&
                                       text[end] != '-'))
                return true;
        }
        return false;
    }

    // Declarations are read in name order with the most derived value of each name, so a template's
    // variable sees the names before it as the instance sets them.
    template <class Writable>
    void RefreshDependents(const std::vector<const json::Value*>& layers, const Writable& writable,
                           std::unordered_set<std::string>& chainDefaults) {
        struct Declaration {
            const std::string* key;
            const json::Value* value;
            std::size_t layer;
        };
        std::map<std::string_view, Declaration> declared;
        for (std::size_t layer = 0; layer < layers.size(); ++layer)
            if (layers[layer]->IsObject())
                for (const auto& [key, value] : layers[layer]->ObjectOrEmpty())
                    if (key.starts_with('$') && !value.IsNull())
                        declared.insert_or_assign(key, Declaration{&key, &value, layer});
        const auto nameOf = [](std::string_view key) { return key.substr(0, key.find('|')); };
        std::unordered_set<std::string_view> changed;
        for (const auto& [key, declaration] : declared) {
            const auto& value = *declaration.value;
            if (!value.IsString() || !value.StringOrEmpty().contains('$'))
                continue;
            bool stale = false, ordered = true;
            for (const auto& [other, source] : declared) {
                if (!Mentions(value.StringOrEmpty(), nameOf(other)))
                    continue;
                ordered = ordered && nameOf(other) < nameOf(key);
                stale = stale || source.layer > declaration.layer || changed.contains(nameOf(other));
            }
            if (!stale || !ordered)
                continue;
            AssignVariable(writable(), *declaration.key, value, &chainDefaults);
            changed.insert(nameOf(key));
        }
    }

    void MergeChildren(std::vector<ChildEntry>& list, const json::Value& controls) {
        if (!controls.IsArray())
            return;
        if (list.empty())
            list.reserve(controls.ArrayOrEmpty().size());
        for (const json::Value& element : controls.ArrayOrEmpty()) {
            if (!element.IsObject())
                continue;
            for (const auto& member : element.ObjectOrEmpty()) {

                list.push_back({&member.first, &member.second});
            }
        }
    }

    json::Value WheelStates(const json::Value& authored, const Scope& vars) {
        const VarScope outer{vars, &globals};
        const auto* list = &authored;
        for (int level = 0; level < 16 && list && list->IsString() && list->StringOrEmpty().starts_with('$'); ++level)
            list = outer.Find(list->StringOrEmpty());
        if (!list || !list->IsArray())
            return Sub(authored, vars, &report.unresolvedVariables);
        auto states = json::Value::MakeArray();
        for (const auto& state : list->ArrayOrEmpty()) {
            if (!state.IsObject())
                continue;
            if (const auto* ignored = state.Find("ignored")) {
                const auto flag = Sub(*ignored, vars, &report.unresolvedVariables);
                if (Truthy(flag))
                    continue;
            }
            Scope local(&vars);
            for (const auto& [key, declared] : state.ObjectOrEmpty())
                if (key.starts_with('$') && !declared.IsNull())
                    AssignVariable(local, key, declared);
            if (const auto* conditional = state.Find("variables")) {
                const auto entries = conditional->IsArray() ? std::span<const json::Value>(conditional->ArrayOrEmpty())
                                                            : std::span<const json::Value>(conditional, 1);
                for (const auto& entry : entries) {
                    const auto* requiresValue = entry.Find("requires");
                    if (!requiresValue)
                        continue;
                    auto condition = SubCondition(*requiresValue, local);
                    if (condition.IsString() && IsExpression(condition.StringOrEmpty())) {
                        json::Value result;
                        if (!EvalExpression(condition.StringOrEmpty(), {}, result))
                            continue;
                        condition = std::move(result);
                    }
                    if (Truthy(condition))
                        for (const auto& [key, declared] : entry.ObjectOrEmpty())
                            if (key.starts_with('$'))
                                AssignVariable(local, key, declared);
                }
            }
            auto resolved = json::Value::MakeObject();
            if (const auto* name = state.Find("control_name"))
                resolved.Set("control_name", Sub(*name, local, &report.unresolvedVariables));
            states.Push(std::move(resolved));
        }
        return states;
    }

    std::unique_ptr<Node> BuildTemplate(const std::string& key, const Scope& vars,
                                        const std::string& parentPath, int depth) {
        const auto ns = templateNamespace;
        return Build(key, json::Value::MakeObject(), ns, vars, parentPath, depth, nullptr, true);
    }

    void ResolveChain(const std::string& ref, const std::string& currentNs,
                      std::vector<const json::Value*>& out, int depth, const Scope& vars,
                      std::vector<const UiLibrary::Def*>& visited) {
        if (depth > 64) {
            report.missingControls.insert("inheritance depth limit: " + ref);
            return;
        }
        std::string ns = currentNs;
        std::string name = ref;
        const size_t dot = ref.find('.');
        if (dot != std::string::npos) {
            if (dot != 0)
                ns = ref.substr(0, dot);
            name = ref.substr(dot + 1);
        }
        const UiLibrary::Def* def = library.Find(ns, name);
        if (!def) {
            report.missingControls.insert(ns + "." + name);
            return;
        }
        if (std::ranges::find(visited, def) != visited.end()) {
            report.missingControls.insert("cyclic inheritance: " + def->ns + "." + name);
            return;
        }
        visited.push_back(def);
        if (def->resolvedJson) {
            out.push_back(def->resolvedJson);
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
        out.push_back(def->json);
    }
};
}

std::unique_ptr<Node> BuildTree(UiLibrary& library, const std::string& reference, const Vars& rootVars,
                                BuildReport& report, bool deferFactories, const Vars* screenBindings,
                                const Vars* environment) {
    Builder builder(library, report, environment ? *environment : library.GlobalVariables(), deferFactories,
                    screenBindings);
    const size_t dot = reference.find('.');
    const std::string ns = dot == std::string::npos ? "" : reference.substr(0, dot);
    const std::string name = dot == std::string::npos ? reference : reference.substr(dot + 1);
    Vars vars = rootVars;
    return builder.BuildDefinition(name + "@" + reference, ns, vars, {}, 0);
}

std::shared_ptr<Node> SpecializeFactory(UiLibrary& library, const DeferredFactory& factory, const Vars& vars,
                                        BuildReport& report, const Vars* environment) {
    Builder builder(library, report, environment ? *environment : library.GlobalVariables(), true);
    return builder.BuildDefinition(factory.key, factory.ns, vars, factory.parentPath, factory.depth);
}

std::shared_ptr<Node> CompileFactory(UiLibrary& library, DeferredFactory& factory, BuildReport& report,
                                     const Vars* environment) {
    if (!factory.attempted) {
        factory.attempted = true;
        if (factory.page) {
            Builder builder(library, report, environment ? *environment : library.GlobalVariables(), true);
            factory.compiled = builder.BuildPage(factory);
            factory.page.reset();
        } else {
            static const Vars empty;
            factory.compiled = SpecializeFactory(library, factory, factory.vars ? *factory.vars : empty,
                                                report, environment);
        }
        factory.vars.reset();
    }
    return factory.compiled;
}
}
