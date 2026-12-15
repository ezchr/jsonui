#include "jsonui/detail/LabelText.hpp"
#include "jsonui/detail/UiExpr.hpp"
#include "jsonui/detail/UiLayout.hpp"
#include "jsonui/detail/UiTextureMeta.hpp"
#include "jsonui/detail/layout/BindingOrder.hpp"
#include "jsonui/detail/layout/Evaluator.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <map>
#include <optional>
#include <unordered_map>

namespace jsonui::engine::layout {
std::string Evaluator::ControlName(std::string control) {
    const auto first = control.find_first_not_of(" ('\"\t");
    if (first == std::string::npos)
        return {};
    const auto last = control.find_last_not_of(" )'\"\t");
    return control.substr(first, last - first + 1);
}

const LNode* Evaluator::FindControl(const std::string& name, bool siblingOnly, bool ancestorOnly) const {
    if (!activeScope || name.empty())
        return nullptr;
    if (!siblingOnly && ancestorOnly) {
        for (const NameScope* scope = activeScope; scope; scope = scope->parent)
            if (scope->owner->id == name)
                return scope->owner;
        return nullptr;
    }
    const auto* root = activeScope;
    if (siblingOnly) {
        root = root->parent;
    } else {
        while (root->parent)
            root = root->parent;
    }
    if (!root)
        return nullptr;

    std::unordered_map<const LNode*, const NameScope*> activeChildren;
    for (auto* scope = activeScope; scope != root; scope = scope->parent)
        activeChildren.emplace(scope->parent->owner, scope);

    struct Candidate {
        const LNode* node;
        const NameScope* scope;
    };

    std::vector<Candidate> queue{{root->owner, root}};
    for (std::size_t i = 0; i < queue.size(); ++i) {
        const auto [node, scope] = queue[i];
        if (node->id == name)
            return node;

        const auto firstChild = queue.size();
        const auto active = activeChildren.find(node);
        const auto* childScope = active == activeChildren.end() ? nullptr : active->second;
        bool queuedActive = false;
        const auto append = [&](const LNode* child) {
            if (!child)
                return;
            const bool isActive = childScope && childScope->owner == child;
            queue.push_back({child, isActive ? childScope : nullptr});
            queuedActive |= isActive;
        };
        if (scope && !scope->pendingChildren.empty()) {
            // Binding dependencies can build a later sibling first. Lookup still uses document order.
            for (std::size_t j = 0; j < scope->pendingChildren.size(); ++j) {
                if (childScope && j == scope->childIndex && !scope->pendingChildren[j] &&
                    node->src->children[j].get() == childScope->owner->src)
                    append(childScope->owner);
                else
                    append(scope->pendingChildren[j]);
            }
        } else {
            for (const auto& child : node->kids)
                append(child.get());
        }
        if (childScope && !queuedActive)
            append(childScope->owner);
        if (!siblingFactoryOutputs.empty()) {
            std::vector<const SiblingFactoryOutput*> outputs;
            const auto collectOutput = [&](const LNode* child) {
                if (const auto found = siblingFactoryOutputs.find(child);
                    found != siblingFactoryOutputs.end())
                    outputs.push_back(&found->second);
            };
            for (std::size_t child = firstChild; child < queue.size(); ++child)
                collectOutput(queue[child].node);
            for (std::size_t outputIndex = 0; outputIndex < outputs.size(); ++outputIndex) {
                const auto& output = *outputs[outputIndex];
                const auto before = queue.size();
                for (const auto& child : output.children) {
                    if (childScope && childScope->owner == child.get())
                        continue;
                    collectOutput(child.get());
                    append(child.get());
                }
                const auto first = queue.begin() + static_cast<std::ptrdiff_t>(firstChild);
                if (output.front)
                    std::rotate(first, queue.begin() + static_cast<std::ptrdiff_t>(before), queue.end());
                if (output.maximum > 0 &&
                    queue.size() - firstChild > static_cast<std::size_t>(output.maximum)) {
                    const auto keep = static_cast<std::ptrdiff_t>(output.maximum);
                    if (output.front)
                        queue.erase(first + keep, queue.end());
                    else
                        queue.erase(first, queue.end() - keep);
                }
            }
        }
    }
    return nullptr;
}

const LNode* Evaluator::FindViewSource(const LNode& node, const json::Value& binding,
                                       const Vars* vars) const {
    const auto* source = binding.Find("source_control_name");
    const auto name = source ? ControlName(ResolveValue(node, *source, vars).StringOr("")) : std::string{};
    if (name.empty())
        return &node;
    const auto flag = [&](const char* property) {
        const auto* value = binding.Find(property);
        return value && ResolveValue(node, *value, vars).BoolOr(false);
    };
    return FindControl(name, flag("resolve_sibling_scope"), flag("resolve_ancestor_scope"));
}

void Evaluator::WrapFinal(LNode& n) {
    const float scale = FontScale(n);
    const FontKind font = n.font;
    n.lines.clear();
    if (n.text.empty())
        return;

    const float wrap = n.splitLongWords ? std::trunc(n.w) : std::max(n.w, n.textWidth) + 0.01f;
    const auto measure = [&](const std::string& s) {
        return Measure(s, scale, font);
    };
    n.lines = WrapLabelText(n.text, wrap, measure, n.splitLongWords);
}

bool Evaluator::Lookup(const LNode& n, const std::string& name, const Vars* vars, json::Value& out) const {
    if (name.empty())
        return false;
    if (name[0] == '#') {
        if (const json::Value* v = n.bag.Find(name)) {
            out = *v;
            return true;
        }
        if (const auto* defaults = n.src->props.Find("property_bag"); defaults && defaults->IsObject()) {
            if (const auto* declared = defaults->Find(name)) {
                const auto key = std::pair{&n, name};
                if (defaultReads.size() >= 64 || std::ranges::find(defaultReads, key) != defaultReads.end())
                    return false;
                defaultReads.push_back(key);

                struct PopRead {
                    decltype(defaultReads)& reads;

                    ~PopRead() {
                        reads.pop_back();
                    }
                } pop{defaultReads};

                out = ResolveValue(n, *declared, vars);
                return true;
            }
        }
        const bool gated = std::ranges::find(n.gatedBindingTargets, name) != n.gatedBindingTargets.end();
        if (!gated && n.rawChatIndex >= 0 && (name == "#text" || name == "#chat_text") &&
            data.CollectionValue("chat_text_grid", n.rawChatIndex, "#chat_text", out))
            return true;

        if (name == "#index" && n.index >= 0) {
            out = json::Value(n.index);
            return true;
        }
        if (name == "#collection_name" && !n.collection.empty()) {
            out = json::Value(n.collection);
            return true;
        }
        if (name == "#visible") {
            out = json::Value(n.visible);
            return true;
        }
        if (name == "#enabled") {
            out = json::Value(n.enabled);
            return true;
        }
        if (const auto* value = n.p.Find(name.substr(1)); value && !value->IsNull()) {
            out = *value;
            return true;
        }
        if (const auto* value = n.src->props.Find(name.substr(1));
            value && !value->IsNull() &&
            !(value->IsString() && !value->IsLiteralString() && value->string.starts_with('#'))) {
            out = *value;
            return true;
        }

        if (gated)
            return false;
        if (n.index >= 0 && !n.collection.empty() && data.CollectionValue(n.collection, n.index, name, out))
            return true;
        return data.Global(name, out);
    }
    if (name[0] == '$' && vars) {
        auto it = vars->find(name);
        if (it != vars->end()) {
            out = it->second;
            return true;
        }
    }
    return false;
}

json::Value Evaluator::Resolve(const LNode& n, const json::Value& v, const Vars* vars) const {
    if (!v.IsString() || v.IsLiteralString())
        return v;
    const std::string& s = v.string;
    if (s.empty())
        return v;
    if (s[0] == '#' || (s[0] == '$' && s.find_first_of(" ()") == std::string::npos)) {
        json::Value out;
        if (Lookup(n, s, vars, out))
            return out;
        return s[0] == '#' ? json::Value() : v;
    }
    if (IsExpression(s)) {
        ExprEnv env;
        env.binding = [&](const std::string& name, json::Value& out) {
            return Lookup(n, name, vars, out);
        };
        env.variable = [&](const std::string& name, json::Value& out) {
            return Lookup(n, name, vars, out);
        };
        json::Value result;
        if (EvalExpression(s, env, result))
            return result;
        return json::Value();
    }
    return v;
}

void Evaluator::MaterializeDefaults(LNode& n, const Vars* vars) const {
    const auto* defaults = n.src->props.Find("property_bag");
    if (!defaults || !defaults->IsObject())
        return;
    std::vector<std::pair<std::string, json::Value>> resolved;
    for (const auto& [name, declared] : defaults->object) {
        if (!n.bag.Find(name)) {
            json::Value value;
            if (Lookup(n, name, vars, value))
                resolved.emplace_back(name, std::move(value));
        }
    }
    for (auto& [name, value] : resolved) {
        n.defaultKeys.push_back(name);
        n.bag.Set(name, std::move(value));
    }
}

void Evaluator::ApplyOffsetBinding(LNode& n, std::string_view target, const Vars* vars) const {
    if (target == "#offset") {
        if (!n.anchoredOffset)
            return;
        n.anchoredOffset->relative = false;
    } else {
        const auto* authored = n.src->props.Find("use_anchored_offset");
        if (!authored)
            return;
        const auto flag = ResolveValue(n, *authored, vars);
        if (!flag.BoolOr(flag.Integer().value_or(0) != 0))
            return;
        const auto fraction = [&](const char* name) {
            json::Value value;
            const auto* defaults = n.src->props.Find("property_bag");
            if (n.bag.Find(name) || (defaults && defaults->Find(name)))
                Lookup(n, name, vars, value);
            const float scalar = float(value.IsBool() ? value.boolean : value.NumberOr(0));
            return std::isfinite(scalar) ? scalar : 0.f;
        };
        const std::array fractions{fraction("#anchored_offset_value_x"),
                                   fraction("#anchored_offset_value_y")};
        if (n.anchoredOffset && n.anchoredOffset->fractions == fractions)
            return;
        n.anchoredOffset = AnchoredOffset{fractions};
    }
    if (services.anim)
        services.anim->anchoredOffsets.insert_or_assign(n.instanceKey, *n.anchoredOffset);
}

void Evaluator::ApplyBindings(LNode& n, const std::vector<Collection>& collections, const Vars* vars,
                              bool parentVisible) {

    for (const auto& key : n.defaultKeys)
        n.bag.Erase(key);
    n.defaultKeys.clear();
    n.gatedBindingTargets.clear();
    if (services.anim) {
        const auto& offsets = services.anim->anchoredOffsets;
        if (const auto it = offsets.find(n.instanceKey); it != offsets.end())
            n.anchoredOffset = it->second;
    }

    const auto& order = [&]() -> const std::vector<std::size_t>& {
        if (n.src->hasBindingPlan || n.src->bindings.size() < 2)
            return n.src->propertyBindingOrder;
        auto [entry, inserted] = propertyOrders.try_emplace(n.src);
        if (inserted)
            entry->second = PropertyBindingOrder(*n.src);
        return entry->second;
    }();
    bool hasGated = false;
    for (int pass = 0; pass == 0 || (pass == 1 && hasGated); ++pass) {
        for (size_t i = 0; i < n.src->bindings.size(); ++i) {
            const auto bi = order.empty() ? i : order[i];
            const auto& b = n.src->bindings[bi];
            if (!b.IsObject())
                continue;

            if (const auto* ignored = b.Find("ignored")) {
                const auto flag = ResolveValue(n, *ignored, vars);
                if ((flag.IsBool() || flag.IsNumber()) && Truthy(flag))
                    continue;
            }
            const auto* bindingType = b.Find("binding_type");
            const auto type = bindingType ? bindingType->StringOr("global") : "global";
            if (type == "none")
                continue;
            const auto* gate = b.Find("binding_condition");
            // View subscriptions and collection membership are maintained independently of controller reads.
            const auto condition = gate && type != "view" && type != "collection_details"
                                       ? ResolveValue(n, *gate, vars).StringOr("none")
                                       : "none";
            const bool gated = condition == "visible" || condition == "always_when_visible" ||
                               condition == "visibility_changed";
            if (pass == 0 && (gated || condition == "once")) {
                const auto* target = b.Find("binding_name_override");
                if (!target || !target->IsString())
                    target = b.Find("binding_name");
                if (target && target->IsString() && target->string.starts_with('#'))
                    n.gatedBindingTargets.push_back(target->string);
            }
            if (gated)
                hasGated = true;
            if (gated != (pass == 1))
                continue;
            bool visible = parentVisible;
            if (gated) {
                const auto* defaults = n.src->props.Find("property_bag");
                if (n.bag.Find("#visible") || (defaults && defaults->Find("#visible"))) {
                    json::Value value;
                    if (Lookup(n, "#visible", vars, value))
                        visible = visible && Truthy(value);
                } else if (const auto* v = n.src->props.Find("visible")) {
                    const auto resolved = Resolve(n, *v, vars);
                    visible =
                        visible && (Truthy(resolved) || (resolved.IsString() && resolved.string.empty()));
                }
            }
            AnimHost::BindingRec* rec = nullptr;
            if (services.anim) {
                auto& state = services.anim->bindingRecs;
                const std::string key =
                    n.instanceKey + "|binding:" + std::to_string(bi) + ":" +
                    (bi < n.src->bindingSignatures.size() ? n.src->bindingSignatures[bi] : b.Dump());
                if (state.size() < 131072 || state.contains(key)) {
                    rec = &state[key];
                    rec->ownerKey = n.instanceKey;
                    if (rec->seen != services.anim->epoch) {
                        rec->previousVisible = rec->seen + 1 == services.anim->epoch && rec->visible;
                        rec->seen = services.anim->epoch;
                    }
                    rec->visible = visible;
                }
            }
            const auto apply = [&](const std::string& target, json::Value value) {
                const bool offset = target == "#offset" || target == "#anchored_offset_value_x" ||
                                    target == "#anchored_offset_value_y";
                const bool deliverOffset =
                    offset && (!rec || !rec->delivered || rec->value.Dump() != value.Dump());
                if (rec) {
                    rec->value = value;
                    rec->hasValue = true;
                    rec->delivered = true;
                }
                n.bag.Set(target, std::move(value));
                if (deliverOffset)
                    ApplyOffsetBinding(n, target, vars);
            };
            const auto missing = [&](const std::string& target) {
                if (rec) {
                    rec->delivered = false;
                    if (rec->hasValue)
                        n.bag.Set(target, rec->value);
                }
                if ((!rec || !rec->hasValue) && target == "#visible" && !n.bag.Find(target))
                    n.bag.Set(target, json::Value(false));
            };
            if (type == "collection_details") {
                const auto* name = b.Find("binding_collection_name");
                const std::string wanted = name ? ResolveValue(n, *name, vars).StringOr("") : "";
                const auto* prefix = b.Find("binding_collection_prefix");
                const std::string qualifier = prefix ? ResolveValue(n, *prefix, vars).StringOr("") : "";
                const auto property = [&](std::string_view suffix) {
                    return qualifier.empty() ? "#" + std::string(suffix)
                                             : "#" + qualifier + "_" + std::string(suffix);
                };
                if (wanted.empty()) {

                    std::map<std::string, int> memberships;
                    for (const auto& collection : collections)
                        memberships.insert_or_assign(collection.name, collection.index);
                    auto list = json::Value::MakeArray();
                    for (const auto& [collection, index] : memberships) {
                        auto member = json::Value::MakeObject();
                        member.Set("collection_name", json::Value(collection));
                        member.Set("collection_index", json::Value(index));
                        list.Push(std::move(member));
                    }
                    n.bag.Set(property("collections"), std::move(list));
                } else {
                    for (auto it = collections.rbegin(); it != collections.rend(); ++it) {
                        if (it->name != wanted)
                            continue;
                        n.bag.Set(property("collection_name"), json::Value(it->name));
                        n.bag.Set(property("collection_index"), json::Value(it->index));

                        if (qualifier.empty())
                            n.bag.Set("#index", json::Value(it->index));
                        break;
                    }
                }
                continue;
            }
            if (type == "view") {
                const json::Value* expr = b.Find("source_property_name");
                const json::Value* target = b.Find("target_property_name");
                if (!expr || !expr->IsString() || !target || !target->IsString())
                    continue;
                const auto* source = FindViewSource(n, b, vars);
                if (!source) {
                    missing(target->string);
                    continue;
                }
                json::Value result;
                std::string text = expr->string;
                if (!IsExpression(text) && !text.empty() && (text[0] == '#' || text[0] == '$')) {
                    if (!Lookup(*source, text, vars, result)) {
                        missing(target->string);
                        continue;
                    }
                    if (result.IsString() && !result.IsLiteralString() && result.string.size() > 1 &&
                        result.string[0] == '#' && result.string != target->string)
                        if (const json::Value* named = n.bag.Find(result.string))
                            result = *named;
                } else {
                    ExprEnv env;
                    env.binding = [&](const std::string& name, json::Value& out) {
                        return Lookup(*source, name, vars, out);
                    };
                    env.variable = [&](const std::string& name, json::Value& out) {
                        return Lookup(*source, name, vars, out);
                    };
                    if (!EvalExpression(text, env, result)) {
                        missing(target->string);
                        continue;
                    }
                }

                apply(target->string, std::move(result));
                continue;
            }
            const json::Value* nameJson = b.Find("binding_name");
            if (!nameJson || !nameJson->IsString() || nameJson->string.empty())
                continue;
            const std::string name = nameJson->string;
            std::string target = name;
            if (const json::Value* o = b.Find("binding_name_override"); o && o->IsString())
                target = o->string;
            json::Value value;
            bool have = false;

            int row = -1;
            std::string rowCollection;
            if (type == "collection") {
                const json::Value* c = b.Find("binding_collection_name");
                rowCollection = c && c->IsString() ? c->string : std::string();
                for (size_t i = collections.size(); i-- > 0;)
                    if (collections[i].name == rowCollection) {
                        row = collections[i].index;
                        break;
                    }
            }
            bool blocked = (condition == "visible" || condition == "always_when_visible") && !visible;
            if (condition == "once") {
                blocked = (type == "collection" && row < 0) || (rec && rec->readOnce);
                if (rec && !blocked)
                    rec->readOnce = true;
            } else if (condition == "visibility_changed" && rec) {
                blocked = visible == rec->previousVisible;
            }
            if (blocked) {
                if (rec) {
                    rec->delivered = false;
                    if (rec->hasValue)
                        n.bag.Set(target, rec->value);
                }
                continue;
            }
            if (IsExpression(name)) {

                ExprEnv env;
                env.binding = [&](const std::string& nm, json::Value& out) {
                    if (row >= 0 && data.CollectionValue(rowCollection, row, nm, out))
                        return true;
                    return Lookup(n, nm, vars, out);
                };
                env.variable = [&](const std::string& nm, json::Value& out) {
                    return Lookup(n, nm, vars, out);
                };
                have = EvalExpression(name, env, value);
            } else if (type == "collection") {
                if (row >= 0)
                    have = data.CollectionValue(rowCollection, row, name, value);
            } else {
                have = data.Global(name, value);
            }
            if (have)
                apply(target, std::move(value));
            else
                missing(target);
        }
    }
}

json::Value Evaluator::ResolveValue(const LNode& n, const json::Value& v, const Vars* vars) const {
    if (v.IsArray()) {
        auto out = json::Value::MakeArray();
        out.array.reserve(v.array.size());
        for (const auto& element : v.array)
            out.array.push_back(ResolveValue(n, element, vars));
        return out;
    }
    return Resolve(n, v, vars);
}

bool Evaluator::Dynamic(const json::Value& v) {
    if (v.IsString())
        return !v.IsLiteralString() && !v.string.empty() &&
               (v.string[0] == '#' || v.string[0] == '$' || IsExpression(v.string));
    if (v.IsArray())
        return std::ranges::any_of(v.array, [](const auto& e) {
            return Dynamic(e);
        });
    return false;
}

void Evaluator::ResolveProps(LNode& n, const Vars* vars, bool dynamicOnly) {
    if (!dynamicOnly)
        n.p.object.reserve(n.src->props.object.size());
    for (const auto& [key, v] : n.src->props.object) {
        if (key == "controls" || key == "bindings")
            continue;

        const bool buttonMappings = key == "button_mappings";
        const bool literalClipEvent =
            key == "clip_state_change_event" && v.IsString() && v.string.starts_with('#');
        const bool dynamic = (!literalClipEvent && Dynamic(v)) || buttonMappings;
        if (dynamicOnly && !dynamic)
            continue;
        auto resolved = dynamic ? ResolveValue(n, v, vars) : v;
        if (buttonMappings && resolved.IsArray())
            for (auto& mapping : resolved.array)
                for (auto& [field, value] : mapping.object)
                    if (Dynamic(value))
                        value = ResolveValue(n, value, vars);
        if (dynamicOnly)
            n.p.Set(key, std::move(resolved));
        else
            n.p.object.emplace_back(key, std::move(resolved));
    }

    if (n.IsImage()) {
        if (const auto* system = n.p.Find("texture_file_system");
            system && (!system->IsString() || system->string.empty()))
            n.p.Erase("texture_file_system");
        if (services.anim) {
            const auto& slices = services.anim->imageSlices;
            if (const auto it = slices.find(n.instanceKey); it != slices.end())
                n.nineSliceOverride = it->second;
        }
        std::array<float, 4> margins{};
        if (ReadNineSliceMargins(n.bag.Find("#nineslice_size"), margins)) {
            const auto nonzero = [](float margin) {
                return margin != 0.f;
            };
            std::array<float, 4> authored{};
            if (n.nineSliceOverride || std::ranges::any_of(margins, nonzero) ||
                (ReadNineSliceMargins(n.p.Find("nineslice_size"), authored) &&
                 std::ranges::any_of(authored, nonzero))) {
                n.nineSliceOverride = margins;
                if (services.anim)
                    services.anim->imageSlices.insert_or_assign(n.instanceKey, margins);
            }
        }
    }

    for (const auto& [key, value] : n.bag.object) {
        if (key == "#texture_file_system" && n.IsImage()) {
            n.p.Set("texture_file_system", json::Value(value.StringOr("")));
            continue;
        }
        if (key == "#texture" && n.IsImage()) {
            auto path = value.StringOr("");
            if (path.size() > 1023)
                path.clear();
            n.p.Set("texture", json::Value(std::move(path)));
            continue;
        }
        if (key == "#modal") {
            n.p.Set("modal", json::Value(value.BoolOr(false)));
            continue;
        }
        if (key == "#offset") {
            auto offset = json::Value::MakeArray();
            for (std::size_t axis = 0; axis < 2; ++axis) {
                float component = 0.f;
                if (value.IsArray() && axis < value.array.size()) {
                    const auto& item = value.array[axis];
                    component = float(item.IsBool() ? item.boolean : item.NumberOr(0));
                }
                offset.Push(json::Value(std::isfinite(component) ? double(component) : 0.));
            }
            n.p.Set("offset", std::move(offset));
            continue;
        }
        if (key.size() < 2 || key[0] != '#' || value.IsNull())
            continue;
        const std::string prop = key.substr(1);

        if (prop == "text") {
            const auto* declared = n.src->props.Find("text");
            if (declared && declared->IsString() && declared->string != "#text" && Dynamic(*declared))
                continue;
        }
        if (prop == "texture" || prop == "texture_file_system" || prop == "uv" || prop == "uv_size" ||
            prop == "color" || prop == "size" || prop == "max_size" || prop == "min_size" ||
            prop == "enabled" || prop == "keep_ratio" || prop == "fill" || prop == "grayscale" ||
            prop == "bilinear" || prop == "allow_debug_missing_texture" || prop == "text" ||
            prop == "layer" || prop == "visible" || prop == "anchor_from" || prop == "anchor_to" ||
            prop == "clip_ratio" || prop == "font_scale_factor" || prop == "font_size" ||
            prop == "text_alignment" || prop == "shadow" || prop == "line_padding" ||
            prop == "locked_color" || prop == "locked_alpha" || prop == "alpha" || prop == "clips_children" ||
            prop == "clip_offset" || prop == "allow_clipping" || prop == "clip_direction" ||
            prop == "clip_pixelperfect" || prop == "propagate_alpha" || prop == "orientation" ||
            prop == "grid_dimensions" || prop == "grid_position" || prop == "font_type" ||
            prop == "backup_font_type" || prop == "localize" || prop == "priority" ||
            prop == "use_priority" || prop == "focus_enabled" || prop == "focus_identifier" ||
            prop == "default_focus_precedence" || prop == "focus_change_up" || prop == "focus_change_down" ||
            prop == "focus_change_left" || prop == "focus_change_right" || prop == "use_child_anchors" ||
            prop == "use_anchored_offset")
            n.p.Set(prop, value);
    }

    const auto readFlag = [&](const char* name, bool fallback) {
        if (auto* flag = n.p.Find(name)) {
            const bool enabled =
                flag->BoolOr(flag->Integer().value_or(fallback) != 0 || flag->UnsignedInteger().has_value());
            *flag = json::Value(enabled);
        }
    };
    if (n.IsImage()) {
        readFlag("grayscale", false);
        readFlag("bilinear", false);
    }
    if (n.IsLabel()) {
        const auto readNumber = [&](const char* name, double fallback) {
            if (auto* number = n.p.Find(name)) {
                const float resolved =
                    static_cast<float>(number->IsBool() ? number->boolean : number->NumberOr(fallback));
                *number = json::Value(static_cast<double>(resolved));
            }
        };
        readFlag("localize", true);
        readFlag("shadow", false);
        readNumber("font_scale_factor", 1.0);
        readNumber("line_padding", 0.0);
        n.font = LabelTextFont(n.p, services.resolveFont);
    }
}

std::string Evaluator::ResolveText(LNode& n, const Vars* vars) {
    if (const auto* display = n.bag.Find("#edit_display_text"); display && display->IsString())
        return display->string;
    const json::Value* t = n.p.Find("text");
    std::string text;
    if (t && t->IsString())
        text = t->string;
    else if (t && t->IsNumber())
        text = t->Dump();
    if (!t || t->IsNull()) {
        json::Value b;

        if (Lookup(n, "#text", vars, b))
            text = b.IsString() ? b.string : (b.IsNull() ? std::string() : b.Dump());
    }
    if (n.Bool("localize", true) && services.localize && !text.empty())
        text = services.localize(text);
    return text;
}

}
