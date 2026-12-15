#include "jsonui/detail/JsonUi.hpp"
#include "jsonui/detail/UiExpr.hpp"
#include "jsonui/detail/UiReference.hpp"
#include "jsonui/detail/layout/BindingOrder.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <deque>
#include <map>
#include <optional>
#include <span>

namespace jsonui::engine {
using reference::SplitName;

namespace {
constexpr std::array<std::string_view, 24> controlTypes{"button",
                                                        "collection_panel",
                                                        "custom",
                                                        "dropdown",
                                                        "edit_box",
                                                        "factory",
                                                        "grid",
                                                        "grid_page_indicator",
                                                        "image",
                                                        "image_cycler",
                                                        "input_panel",
                                                        "label",
                                                        "label_cycler",
                                                        "panel",
                                                        "screen",
                                                        "scrollbar_box",
                                                        "scroll_track",
                                                        "scroll_view",
                                                        "selection_wheel",
                                                        "slider",
                                                        "slider_box",
                                                        "stack_panel",
                                                        "toggle",
                                                        "tooltip_trigger"};

bool IsNameChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

bool IsVariableName(std::string_view text) {
    return text.size() > 1 && text.front() == '$' && std::all_of(text.begin() + 1, text.end(), [](char c) {
               return IsNameChar(c) || c == '-';
           });
}

std::string Literal(const json::Value& v, bool expression) {
    switch (v.type) {
    case json::Value::Type::Bool:
        return v.boolean ? "true" : "false";
    case json::Value::Type::Number:
        return expression ? ExpressionNumberLiteral(v) : v.Dump();

    case json::Value::Type::String: {
        if (!expression || (!v.IsLiteralString() && v.string.size() > 1 && v.string[0] == '#'))
            return v.string;
        std::string quoted = "'";
        for (const char c : v.string) {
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

struct VarScope {
    const Vars& local;
    const Vars* globals = nullptr;
    const Vars* platform = nullptr;
    const Vars* input = nullptr;

    const json::Value* Find(const std::string& name) const {
        if (auto it = local.find(name); it != local.end() && !it->second.IsNull())
            return &it->second;
        return Global(name);
    }

    const json::Value* Global(const std::string& name) const {
        if (input)
            if (auto it = input->find(name); it != input->end())
                return &it->second;
        if (platform)
            if (auto it = platform->find(name); it != platform->end())
                return &it->second;
        if (globals)
            if (auto it = globals->find(name); it != globals->end() && !it->second.IsNull())
                return &it->second;
        return nullptr;
    }
};

bool RequirementMet(const json::Value& value) {
    return value.IsString() ? !value.string.empty() : Truthy(value);
}

json::Value ResolveVariableAlias(const json::Value& value, const VarScope& vars) {
    const auto* list = &value;
    for (int depth = 0; depth < 16 && list->IsString() && list->string.starts_with('$'); ++depth) {
        list = vars.Find(list->string);
        if (!list)
            return {};
    }
    return *list;
}

json::Value SubstituteImpl(const json::Value& value, const VarScope& vars,
                           std::unordered_set<std::string>* unresolved, int depth) {
    if (depth > 16 || value.IsLiteralString())
        return value;
    switch (value.type) {
    case json::Value::Type::String: {
        const std::string& s = value.string;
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
                        for (int i = depth; i < 16 && result.IsString() && IsExpression(result.string); ++i) {
                            const auto expression = SubstituteImpl(result, vars, unresolved, i + 1);
                            if (!EvalExpression(expression.string, {}, result) || result.IsNull())
                                return value;
                        }
                    }
                    if (result.IsString())
                        return json::Value::MakeLiteralString(std::move(result.string));
                    return result;
                }
                return SubstituteImpl(*found, vars, unresolved, depth + 1);
            }
            if (!s.contains('-')) {
                if (unresolved)
                    unresolved->insert(s);
                return value;
            }
        }
        const bool expression = IsExpression(s);
        std::string out;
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
                out += s[i++];
                continue;
            }
            size_t j = i + 1;
            while (j < s.size() && IsNameChar(s[j]))
                j++;
            const json::Value* found = nullptr;
            if (j < s.size() && s[j] == '-') {
                size_t end = j + 1;
                while (end < s.size() && (IsNameChar(s[end]) || s[end] == '-'))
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
        return json::Value(out);
    }
    case json::Value::Type::Array: {
        json::Value out = json::Value::MakeArray();
        out.array.reserve(value.array.size());
        for (const json::Value& v : value.array)
            out.array.push_back(SubstituteImpl(v, vars, unresolved, depth));
        return out;
    }
    case json::Value::Type::Object: {
        json::Value out = json::Value::MakeObject();
        for (const auto& member : value.object) {
            if (!member.first.empty() && member.first[0] == '$') {
                out.object.emplace_back(member.first, member.second);
                continue;
            }
            out.object.emplace_back(member.first,
                                    member.first == "factory_variables"
                                        ? ResolveVariableAlias(member.second, vars)
                                        : SubstituteImpl(member.second, vars, unresolved, depth));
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
    return SubstituteImpl(value, VarScope{vars}, unresolved, 0);
}

namespace {
struct ChildEntry {
    std::string key;
    const json::Value* value;
};

std::string TemplateKey(const std::string& reference) {
    if (reference.contains('@'))
        return reference;
    const auto dot = reference.find('.');
    const auto name = dot == std::string::npos ? reference : reference.substr(dot + 1);
    return name + "@" + reference;
}

class Builder {
  public:
    Builder(UiLibrary& library, BuildReport& report, const Vars& globals, ScreenEnvironment environment,
            bool deferFactories = false, const Vars* screenBindings = nullptr)
        : library(library), report(report), globals(globals), environment(environment),
          platformVariables(WindowsVariables(environment.profile)),
          inputVariables(InputVariables(environment.inputMode)), deferFactories(deferFactories),
          screenBindings(screenBindings) {
    }

    std::unique_ptr<Node> BuildDefinition(const std::string& key, const std::string& ns, const Vars& vars,
                                          const std::string& parentPath, int depth) {
        templateNamespace = ns;
        return BuildTemplate(key, vars, parentPath, depth);
    }

  private:
    std::unique_ptr<Node>
    Build(const std::string& key, const json::Value& overrides, const std::string& ns, const Vars& parentVars,
          const std::string& parentPath, int depth,
          const std::vector<std::pair<std::string, const json::Value*>>* pending = nullptr,
          bool updateTemplateNamespace = false) {
        if (depth > 64 || report.nodes >= 100000) {
            report.missingControls.insert("template expansion limit: " + key);
            return nullptr;
        }

        const auto resolvedKey = ReferenceKey(key, parentVars);
        std::string ref;
        auto name = SplitName(resolvedKey, &ref);
        if (name.empty())
            name = "{ui_control}";
        if (!ref.empty() && ref[0] == '@')
            ref.erase(0, 1);

        std::vector<const json::Value*> layers;
        if (!ref.empty())
            ResolveChain(ref, ns, parentVars, layers, 0);
        layers.push_back(&overrides);

        std::unordered_map<std::string, std::vector<std::pair<std::string, const json::Value*>>> childPatches;
        const auto routePatch = [&](const std::string& rel, const json::Value* patch) {
            const size_t slash = rel.find('/');
            if (slash == std::string::npos) {
                layers.push_back(patch);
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
            const size_t dot = ref.find('.');
            defName = dot == std::string::npos ? ref : ref.substr(dot + 1);
            if (dot != std::string::npos && dot != 0)
                defNs = ref.substr(0, dot);
        }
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

        for (auto layer = layers.rbegin(); layer != layers.rend(); ++layer) {
            if (const auto* ignored = (*layer)->Find("ignored"); ignored && !ignored->IsNull()) {
                if (IsIgnored(*ignored, parentVars))
                    return nullptr;
                break;
            }
        }

        std::optional<Vars> ownVars;
        auto writable = [&]() -> Vars& {
            if (!ownVars)
                ownVars.emplace(parentVars);
            return *ownVars;
        };
        std::vector<json::Value> runtimeConditions;
        std::map<std::string_view, const json::Value*> declarations;
        const json::Value* conditional = nullptr;
        for (const json::Value* layer : layers) {
            if (!layer->IsObject())
                continue;
            for (const auto& [key, value] : layer->object)
                if (key.starts_with('$') && !value.IsNull())
                    declarations.insert_or_assign(key, &value);
            if (const auto* variables = layer->Find("variables"); variables && !variables->IsNull())
                conditional = variables;
        }
        for (const auto& [key, value] : declarations)
            AssignVariable(writable(), key, *value);
        if (conditional)
            ApplyConditionalVariables(*conditional, parentVars, ownVars, &runtimeConditions);
        const Vars& vars = ownVars ? *ownVars : parentVars;

        std::vector<std::pair<const std::string*, const json::Value*>> propRefs;
        std::vector<const json::Value*> bindingList;
        std::vector<ChildEntry> childList;
        std::deque<json::Value> substitutedLists;
        for (const json::Value* layer : layers) {
            if (!layer->IsObject())
                continue;
            for (const auto& member : layer->object) {
                const std::string& k = member.first;
                if (k.empty() || k[0] == '$' || k == "variables" || k == "modifications" ||
                    k == "namespace" || k == "ignored")
                    continue;
                if (k == "controls") {

                    childList.clear();

                    if (member.second.IsString() && !member.second.string.empty() &&
                        member.second.string[0] == '$')
                        MergeChildren(childList, substitutedLists.emplace_back(
                                                     Sub(member.second, vars, &report.unresolvedVariables)));
                    else
                        MergeChildren(childList, member.second);
                } else if (k == "bindings") {

                    bindingList.clear();
                    const json::Value* list = &member.second;
                    if (list->IsString() && !list->string.empty() && list->string[0] == '$')
                        list = &substitutedLists.emplace_back(
                            Sub(member.second, vars, &report.unresolvedVariables));
                    if (list->IsArray())
                        for (const json::Value& b : list->array)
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

        auto node = std::make_unique<Node>();
        node->name = name;
        node->path = parentPath.empty() ? name : parentPath + "/" + name;
        node->ns = ns;
        node->conditionalVariables = std::move(runtimeConditions);
        report.nodes++;

        json::Value substituted = json::Value::MakeObject();
        substituted.object.reserve(propRefs.size());
        const json::Value* texture = nullptr;
        const json::Value* packedTexture = nullptr;
        std::size_t texturePriority = 0;
        for (const auto& [k, v] : propRefs) {
            if (k->starts_with(reference::packedTexturePrefix)) {
                const std::string_view priority =
                    std::string_view(*k).substr(reference::packedTexturePrefix.size());
                const char* end = priority.data() + priority.size();
                std::size_t parsed = 0;
                const auto result = std::from_chars(priority.data(), end, parsed);
                if (result.ec == std::errc{} && result.ptr == end && parsed > texturePriority) {
                    packedTexture = v;
                    texturePriority = parsed;
                }
            } else if (*k == "texture") {
                texture = v;
                substituted.object.emplace_back(*k, json::Value{});
            } else if (*k == "factory_variables")
                substituted.object.emplace_back(*k, ResolveVariableAlias(*v, Scope(vars)));
            else if (*k == "state_controls")
                substituted.object.emplace_back(*k, *v);
            else
                substituted.object.emplace_back(*k, Sub(*v, vars, &report.unresolvedVariables));
        }
        if (updateTemplateNamespace)
            templateNamespace = defNs;
        const auto* type = substituted.Find("type");
        const std::string typeName = type ? type->StringOr("") : std::string{};
        if (std::ranges::find(controlTypes, typeName) == controlTypes.end()) {
            std::string message = ns + "." + node->path + ": ";
            if (!type || type->IsNull() || (type->IsString() && typeName.empty()))
                message += "Control type is missing";
            else if (!type->IsString())
                message += "Control type must be a string";
            else
                message += "Unknown control type '" + typeName + "'";
            report.invalidControls.insert(std::move(message));
            return nullptr;
        }
        node->type = typeName;
        if (typeName == "label") {
            if (auto* text = substituted.Find("text")) {
                if (text->IsString() && !text->IsLiteralString() && IsExpression(text->string) &&
                    !UsesBindings(text->string) && !text->string.contains('$')) {
                    json::Value result;
                    if (EvalExpression(text->string, {}, result) && !result.IsString() && !result.IsNull())
                        *text = std::move(result);
                }
                if (!text->IsString() && !text->IsNull()) {
                    report.invalidControls.insert(ns + "." + node->path + ": Label text must be a string");
                    *text = json::Value("");
                }
            }
        }
        const auto* renderer = substituted.Find("renderer");
        const bool usesSpriteTexture =
            typeName == "image" || typeName == "image_cycler" ||
            (typeName == "custom" && renderer && renderer->StringOr("") == "panorama_renderer");
        if (usesSpriteTexture && packedTexture && (substituted.Find("uv") || substituted.Find("uv_size")))
            texture = packedTexture;
        if (texture)
            substituted.Set("texture", Sub(*texture, vars, &report.unresolvedVariables));
        node->props = std::move(substituted);

        auto* states = node->props.Find("state_controls");
        if (states) {
            *states = node->type == "selection_wheel" ? WheelStates(*states, vars)
                                                      : Sub(*states, vars, &report.unresolvedVariables);
        }
        if (node->type == "selection_wheel" && (!states || !states->IsArray()))
            report.invalidControls.insert(ns + "." + node->path + ": state_controls must be an array");

        for (const json::Value* b : bindingList) {
            node->bindings.push_back(Sub(*b, vars, &report.unresolvedVariables));
            node->bindingSignatures.push_back(node->bindings.back().Dump());
        }

        if (node->type == "grid" || node->type == "grid_page_indicator") {
            if (const json::Value* tmpl = node->props.Find("grid_item_template");
                tmpl && tmpl->IsString() && !tmpl->string.empty()) {
                node->gridTemplate = BuildTemplate(TemplateKey(tmpl->string), vars, node->path, depth + 1);
            }
        }

        // The instantiated definition supplies the default namespace, even for inherited children.
        for (const ChildEntry& entry : childList) {
            std::vector<std::pair<std::string, const json::Value*>> childPending;
            if (!childPatches.empty())
                if (const auto it = childPatches.find(SplitName(entry.key)); it != childPatches.end())
                    childPending = it->second;
            auto child = Build(entry.key, *entry.value, defNs, vars, node->path, depth + 1,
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
            auto child = Build(entry.first, *entry.second.front().second, defNs, vars, node->path, depth + 1,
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
                    descriptor->environment = environment;
                    descriptor->parentPath = node->path;
                    descriptor->vars = node->factoryVariables;
                    descriptor->depth = depth + 1;
                }
                node->factoryControls.push_back({id, {}, descriptor});
                return;
            }
            auto it = templates.find(key);
            if (it == templates.end()) {
                Builder isolated(library, report, globals, environment, deferFactories, screenBindings);
                std::shared_ptr<Node> value =
                    isolated.BuildDefinition(key, ns, *node->factoryVariables, node->path, depth + 1);
                it = templates.emplace(key, std::move(value)).first;
            }
            if (it->second)
                node->factoryControls.emplace_back(id, it->second);
        };
        const auto parseFactory = [&](const json::Value& factory) {
            if (const auto* n = factory.Find("control_name"); n && n->IsString() && !n->string.empty()) {
                if (!n->string.ends_with('@')) {
                    std::shared_ptr<Node> prototype =
                        BuildTemplate(TemplateKey(n->string), vars, node->path, depth + 1);
                    if (prototype)
                        node->factoryControls.emplace_back(std::string{}, std::move(prototype));
                }
                return;
            }
            if (const auto* ids = factory.Find("control_ids"); ids && ids->IsObject()) {
                auto copied = std::make_shared<Vars>();
                const VarScope scope = Scope(vars);
                if (const auto* names = factory.Find("factory_variables"); names && names->IsArray()) {
                    for (const auto& name : names->array) {
                        if (name.IsString() && name.string.starts_with('$') && scope.Find(name.string))
                            copied->insert_or_assign(name.string, Sub(name, vars, nullptr));
                    }
                }
                node->factoryVariables = std::move(copied);
                for (const auto& [id, value] : ids->object) {
                    if (value.IsString())
                        addTemplate(id, value.string);
                }
            }
        };
        if (const auto* factory = FactoryConfig(node->props, node->type))
            parseFactory(*factory);

        for (const auto& child : node->children) {
            if (node->ns != "hud" || node->name != "chat_panel")
                break;
            const json::Value* factory = child->props.Find("factory");
            const json::Value* name = factory && factory->IsObject() ? factory->Find("name") : nullptr;
            if (!name || !name->IsString() || name->string != "chat_item_factory")
                continue;
            node->type = "custom";
            node->props.Set("type", json::Value(std::string("custom")));
            node->props.Set("renderer", json::Value(std::string("chat_renderer")));
            json::Value zero = json::Value::MakeArray();
            zero.array = {json::Value(0), json::Value(0)};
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

    std::unique_ptr<Node> BuildTemplate(const std::string& key, const Vars& vars,
                                        const std::string& parentPath, int depth) {
        // Standalone constructors share the last template namespace. Inline children use their parent's
        // namespace.
        const auto ns = templateNamespace;
        return Build(key, json::Value::MakeObject(), ns, vars, parentPath, depth, nullptr, true);
    }

    UiLibrary& library;
    BuildReport& report;
    const Vars& globals;
    ScreenEnvironment environment;
    const Vars& platformVariables;
    const Vars& inputVariables;
    bool deferFactories;
    const Vars* screenBindings;
    std::string templateNamespace;

    static const Vars& WindowsVariables(ui_profile profile) {
        const auto defaults = [](bool pocket) {
            return Vars{
                {"$desktop_screen", json::Value(!pocket)},
                {"$pocket_screen", json::Value(pocket)},
                {"$win10_edition", json::Value(true)},
                {"$education_edition", json::Value(false)},
                {"$console_edition", json::Value(false)},
                {"$osx_edition", json::Value(false)},
                {"$pocket_edition", json::Value(false)},
                {"$build_platform_UWP", json::Value(false)},
                {"$apple_os", json::Value(false)},
                {"$google_os", json::Value(false)},
                {"$nx_os", json::Value(false)},
                {"$is_android", json::Value(false)},
                {"$is_chromebook", json::Value(false)},
                {"$is_ios", json::Value(false)},
                {"$is_ps4", json::Value(false)},
                {"$is_ps5", json::Value(false)},
                {"$is_win10_arm", json::Value(false)},
                {"$is_windows_10_mobile", json::Value(false)},
                {"$thirdpartyconsole", json::Value(false)},
                {"$xbox_one", json::Value(false)},
                {"$hide_xbox_live_icon", json::Value(false)},
                {"$is_xboxlive_enabled", json::Value(true)},
                {"$supports_add_friend", json::Value(true)},
                {"$device_must_be_removed_for_xbl_signin", json::Value(false)},
                {"$supports_hand_controllers", json::Value(false)},
                {"$fire_tv", json::Value(false)},
                {"$gear_vr", json::Value(false)},
                {"$is_holographic", json::Value(false)},
                {"$is_living_room_mode", json::Value(false)},
                {"$is_mobile_vr", json::Value(false)},
                {"$is_reality_mode", json::Value(false)},
                {"$is_settopbox", json::Value(false)},
                {"$oculus_rift", json::Value(false)},
                {"$psvr", json::Value(false)},
                {"$pre_release", json::Value(false)},
                {"$beta_build", json::Value(false)},
                {"$creator_build", json::Value(false)},
                {"$is_publish", json::Value(true)},
                {"$test_infrastructure_disabled", json::Value(true)},
                {"$built_with_ore_ui_docs_and_tests", json::Value(false)},
                {"$new_video_settings", json::Value(true)},
                {"$is_improve_input_response_platform_supported", json::Value(true)},
                {"$is_dynamic_textures_platform_supported", json::Value(true)},
            };
        };
        static const Vars classic = defaults(false);
        static const Vars pocket = defaults(true);
        return profile == ui_profile::pocket ? pocket : classic;
    }

    static const Vars& InputVariables(input_mode mode) {
        const auto flags = [](input_mode active) {
            return Vars{
                {"$mouse", json::Value(active == input_mode::keyboard_mouse)},
                {"$touch", json::Value(active == input_mode::touch)},
                {"$game_pad", json::Value(active == input_mode::gamepad)},
                {"$gamepad_and_mouse", json::Value(active == input_mode::gamepad_and_mouse)},
            };
        };
        static const std::array variables{flags(input_mode::none),
                                          flags(input_mode::keyboard_mouse),
                                          flags(input_mode::touch),
                                          flags(input_mode::gamepad),
                                          flags(input_mode::gamepad_and_mouse),
                                          flags(input_mode::motion_controller)};
        const auto index = static_cast<std::size_t>(mode);
        return index < variables.size() ? variables[index] : variables.front();
    }

    VarScope Scope(const Vars& vars) const {
        return {vars, &globals, &platformVariables, &inputVariables};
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

    json::Value Sub(const json::Value& value, const Vars& vars,
                    std::unordered_set<std::string>* unresolved) const {
        return SubstituteImpl(value, Scope(vars), unresolved, 0);
    }

    bool IsIgnored(const json::Value& flag, const Vars& vars) {
        auto value = Sub(flag, vars, &report.unresolvedVariables);
        if (value.IsString() && !value.IsLiteralString() && IsExpression(value.string)) {
            // The constructor evaluates the flag without a controller property bag.
            json::Value result;
            if (EvalExpression(value.string, {}, result))
                value = std::move(result);
        }
        return value.BoolOr(value.Integer().value_or(0) != 0 || value.UnsignedInteger().has_value());
    }

    void ApplyConditionalVariables(const json::Value& conditional, const Vars& parentVars,
                                   std::optional<Vars>& ownVars,
                                   std::vector<json::Value>* runtimeConditions = nullptr) {
        const auto vars = [&]() -> const Vars& {
            return ownVars ? *ownVars : parentVars;
        };
        const auto writable = [&]() -> Vars& {
            if (!ownVars)
                ownVars.emplace(parentVars);
            return *ownVars;
        };
        const auto entries = conditional.IsArray() ? std::span<const json::Value>(conditional.array)
                                                   : std::span<const json::Value>(&conditional, 1);
        for (const json::Value& entry : entries) {
            if (!entry.IsObject())
                continue;
            bool apply = false;
            if (const json::Value* requiresJson = entry.Find("requires")) {
                json::Value condition = Sub(*requiresJson, vars(), &report.unresolvedVariables);
                if (condition.IsString() && !condition.IsLiteralString() && UsesBindings(condition.string)) {
                    json::Value result;
                    if (EvaluateScreenCondition(condition.string, result)) {
                        apply = Truthy(result);
                    } else if (runtimeConditions) {
                        json::Value deferred = json::Value::MakeObject();
                        deferred.Set("requires", condition);
                        for (const auto& [key, value] : entry.object)
                            if (key.starts_with('$'))
                                deferred.Set(key, Sub(value, vars(), nullptr));
                        runtimeConditions->push_back(std::move(deferred));
                        continue;
                    }
                } else if (condition.IsString() && !condition.IsLiteralString() &&
                           IsExpression(condition.string)) {
                    ExprEnv env;
                    json::Value result;
                    apply = EvalExpression(condition.string, env, result) && RequirementMet(result);
                } else {
                    apply = (!condition.IsString() || condition.IsLiteralString() ||
                             !IsVariableName(condition.string)) &&
                            RequirementMet(condition);
                }
            }
            if (!apply)
                continue;
            for (const auto& member : entry.object)
                if (!member.first.empty() && member.first[0] == '$')
                    AssignVariable(writable(), member.first, member.second);
        }
    }

    json::Value WheelStates(const json::Value& value, const Vars& vars) {
        const auto list = ResolveVariableAlias(value, Scope(vars));
        if (!list.IsArray())
            return Sub(value, vars, &report.unresolvedVariables);

        auto states = json::Value::MakeArray();
        states.array.reserve(list.array.size());
        for (const auto& state : list.array) {
            if (!state.IsObject())
                continue;
            if (const auto* flag = state.Find("ignored"); flag && IsIgnored(*flag, vars))
                continue;
            auto resolved = state;
            resolved.Erase("ignored");

            std::optional<Vars> localVars;
            std::map<std::string_view, const json::Value*> declarations;
            for (const auto& [key, declared] : state.object)
                if (key.starts_with('$') && !declared.IsNull())
                    declarations.insert_or_assign(key, &declared);
            if (!declarations.empty()) {
                localVars.emplace(vars);
                for (const auto& [key, declared] : declarations)
                    AssignVariable(*localVars, key, *declared);
            }
            if (const auto* conditional = state.Find("variables"))
                ApplyConditionalVariables(*conditional, vars, localVars);

            const auto& scope = localVars ? *localVars : vars;
            if (const auto* name = state.Find("control_name"))
                resolved.Set("control_name", Sub(*name, scope, &report.unresolvedVariables));
            states.array.push_back(std::move(resolved));
        }
        return states;
    }

    std::string ReferenceKey(std::string_view key, const Vars& vars) {
        // A variable in a control key extends to the next '@', '$', or the end of the key.
        std::string resolved;
        std::size_t start = 0;
        for (auto dollar = key.find('$'); dollar != std::string_view::npos; dollar = key.find('$', start)) {
            resolved.append(key.substr(start, dollar - start));
            const auto end = key.find_first_of("@$", dollar + 1);
            const std::string name(key.substr(dollar, end == std::string_view::npos ? end : end - dollar));
            if (const auto* value = ReferenceValue(name, vars)) {
                resolved.append(value->string);
            } else if (const auto* fallback = ReferenceDefault(name + "|default", vars)) {
                if (fallback->IsString())
                    resolved.append(fallback->string);
                else if (fallback->IsBool())
                    resolved.append(fallback->boolean ? "true" : "false");
            } else {
                report.unresolvedVariables.insert(name);
                resolved.append(name);
            }
            if (end == std::string_view::npos)
                return resolved;
            start = end;
        }
        resolved.append(key.substr(start));
        return resolved;
    }

    const json::Value* ReferenceValue(const std::string& name, const Vars& vars) const {
        const auto local = vars.find(name);
        if (local != vars.end() && local->second.IsString() && !vars.contains(DefaultMark(name)))
            return &local->second;
        if (const auto inherited = vars.find(ReferenceMark(name)); inherited != vars.end())
            return &inherited->second;
        for (const auto* scope : {&inputVariables, &platformVariables, &globals}) {
            const auto value = scope->find(name);
            if (value != scope->end() && value->second.IsString())
                return &value->second;
        }
        return nullptr;
    }

    const json::Value* ReferenceDefault(const std::string& name, const Vars& vars) const {
        for (const auto* scope : {&vars, &inputVariables, &platformVariables, &globals}) {
            const auto value = scope->find(name);
            if (value != scope->end() && !value->second.IsNull())
                return &value->second;
        }
        return nullptr;
    }

    static std::string DefaultMark(const std::string& name) {
        return std::string("\x01") + "default:" + name;
    }

    static std::string ReferenceMark(const std::string& name) {
        return std::string("\x01") + "reference:" + name;
    }

    void AssignVariable(Vars& vars, std::string_view rawName, const json::Value& value) {
        if (value.IsNull())
            return;
        constexpr std::string_view suffix = "|default";
        const bool onlyDefault = rawName.ends_with(suffix);
        const std::string name(rawName.substr(0, rawName.size() - (onlyDefault ? suffix.size() : 0)));
        const std::string marker = DefaultMark(name);
        auto resolved = value.IsString() && value.string.contains('$') ? Sub(value, vars, nullptr) : value;
        if (onlyDefault) {
            vars.insert_or_assign(std::string(rawName), resolved);
            const auto existing = vars.find(name);
            const bool explicitValue =
                existing != vars.end() && !existing->second.IsNull() && !vars.contains(marker);
            if (explicitValue || Scope(vars).Global(name))
                return;
            vars[marker] = json::Value(true);
        } else {
            const auto existing = vars.find(name);
            if (!resolved.IsString() && existing != vars.end() && existing->second.IsString() &&
                !vars.contains(marker)) {
                // Control keys can still find the outer string when an inner scope supplies a different type.
                vars.insert_or_assign(ReferenceMark(name), existing->second);
            }
            vars.erase(marker);
        }
        vars.insert_or_assign(name, std::move(resolved));
    }

    void MergeChildren(std::vector<ChildEntry>& list, const json::Value& controls) {
        if (!controls.IsArray())
            return;
        for (const json::Value& element : controls.array) {
            if (!element.IsObject())
                continue;
            for (const auto& member : element.object) {

                list.push_back({member.first, &member.second});
            }
        }
    }

    void ResolveChain(const std::string& ref, const std::string& currentNs, const Vars& vars,
                      std::vector<const json::Value*>& out, int depth) {
        if (depth > 32)
            return;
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
        if (def->resolvedJson) {
            out.push_back(def->resolvedJson);
            return;
        }
        std::string parent;
        SplitName(def->key, &parent);
        if (!parent.empty()) {
            parent = ReferenceKey(parent, vars);
            if (parent.starts_with('@'))
                parent.erase(0, 1);
            if (!parent.empty())
                ResolveChain(parent, def->ns, vars, out, depth + 1);
        }
        out.push_back(def->json);
    }
};
}

std::unique_ptr<Node> BuildTree(UiLibrary& library, const std::string& reference, const Vars& rootVars,
                                BuildReport& report, bool deferFactories, const Vars* screenBindings,
                                ScreenEnvironment environment) {
    Builder builder(library, report, library.GlobalVariables(), environment, deferFactories, screenBindings);
    const size_t dot = reference.find('.');
    const std::string ns = dot == std::string::npos ? "" : reference.substr(0, dot);
    const std::string name = dot == std::string::npos ? reference : reference.substr(dot + 1);
    Vars vars = rootVars;
    return builder.BuildDefinition(name + "@" + reference, ns, vars, {}, 0);
}

std::shared_ptr<Node> SpecializeFactory(UiLibrary& library, const DeferredFactory& factory, const Vars& vars,
                                        BuildReport& report) {
    Builder builder(library, report, library.GlobalVariables(), factory.environment, true);
    return builder.BuildDefinition(factory.key, factory.ns, vars, factory.parentPath, factory.depth);
}

std::shared_ptr<Node> CompileFactory(UiLibrary& library, DeferredFactory& factory, BuildReport& report) {
    if (!factory.attempted) {
        factory.attempted = true;
        BuildReport built;
        built.nodes = report.nodes;
        factory.compiled = SpecializeFactory(library, factory, factory.vars ? *factory.vars : Vars{}, built);
        report.nodes = built.nodes;
        report.structuralBindings.merge(built.structuralBindings);
        report.missingControls.merge(built.missingControls);
        report.unresolvedVariables.merge(built.unresolvedVariables);
        factory.invalidControls = std::move(built.invalidControls);
        factory.vars.reset();
    }
    report.invalidControls.insert(factory.invalidControls.begin(), factory.invalidControls.end());
    return factory.compiled;
}
}
