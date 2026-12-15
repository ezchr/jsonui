#include "Document.hpp"
#include <algorithm>
#include <iterator>
#include <jsonui/detail/UiReference.hpp>
#include <stdexcept>
#include <unordered_set>

namespace jsonui::preview {
namespace {
using engine::reference::SplitName;

bool valid_scope(std::string_view s) {
    return !s.empty() && std::ranges::all_of(s, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
               c == '-';
    });
}

std::string qualified(std::string_view scope, std::string ref) {
    if (ref.starts_with('@'))
        ref.erase(0, 1);
    return ref.contains('.') ? ref : std::string(scope) + "." + ref;
}

// Only inspect inheritance here. The actual compiler still owns resolution, globals and overrides.
std::string effective_type(context& base, const value& doc, std::string_view scope, std::string key,
                           const value& def, std::unordered_set<std::string>& visited) {
    if (const auto* type = def.Find("type"); type && type->IsString())
        return type->StringOrEmpty();
    if (def.Has("anim_type"))
        return "animation";
    std::string ref;
    SplitName(key, &ref);
    if (ref.empty() || ref.contains('$') || visited.size() >= 64)
        return {};
    auto name = qualified(scope, ref);
    if (!visited.insert(name).second)
        return {};
    const auto dot = name.find('.');
    const auto ns = name.substr(0, dot);
    const auto control = name.substr(dot + 1);
    if (ns == doc.Find("namespace")->StringOrEmpty()) {
        for (const auto& [local_key, local] : doc.ObjectOrEmpty())
            if (local.IsObject() && SplitName(local_key) == control)
                return effective_type(base, doc, ns, local_key, local, visited);
    }
    try {
        auto parent = base.definition_document(name);
        for (const auto& [parent_key, parent_def] : parent.ObjectOrEmpty())
            if (parent_def.IsObject())
                return effective_type(base, doc, ns, parent_key, parent_def, visited);
    } catch (const std::invalid_argument&) {
        // Missing resources are diagnosed during actual compilation.
    }
    return {};
}
}

document_selection prepare_document(context& base, std::string_view source, std::string_view scope,
                                    std::string_view preferred) {
    if (source.empty() || source.size() > 2 * 1024 * 1024)
        throw std::invalid_argument("Document is empty or exceeds 2 MiB");
    if (source.starts_with("\xef\xbb\xbf"))
        source.remove_prefix(3);
    value doc;
    std::string error, ignored;
    if (!value::Parse(source, doc, error)) {
        // Common clipboard selection: a property without its enclosing object, often ending in a comma.
        if (!value::Parse("{\n" + std::string(source) + "\n}", doc, ignored)) {
            value fragment;
            if (!value::Parse("[\n" + std::string(source) + "\n]", fragment, ignored) ||
                !fragment.IsArray() || fragment.ArrayOrEmpty().size() != 1)
                throw std::invalid_argument(error);
            doc = fragment.ArrayOrEmpty().front();
        }
    }
    if (!doc.IsObject() && !doc.IsArray())
        throw std::invalid_argument("Expected a JSON UI object or array of controls");
    if (!doc.IsObject() || !doc.Has("namespace")) {
        if (!valid_scope(scope))
            throw std::invalid_argument("Enter a valid fragment namespace (for example preview or common)");
        auto wrapped = value::MakeObject();
        wrapped.Set("namespace", value(std::string(scope)));
        if (doc.IsArray()) {
            auto panel = value::MakeObject();
            panel.Set("type", value("panel"));
            panel.Set("size", value(value::Array{value("100%"), value("100%")}));
            panel.Set("controls", std::move(doc));
            wrapped.Set("main", std::move(panel));
        } else if ((doc.Find("type") && doc.Find("type")->IsString()) ||
                   (doc.Find("controls") && doc.Find("controls")->IsArray()) ||
                   (doc.Find("texture") && doc.Find("texture")->IsString()) ||
                   (doc.Find("text") && doc.Find("text")->IsString())) {
            wrapped.Set("main", std::move(doc));
        } else {
            for (const auto& [key, def] : doc.ObjectOrEmpty())
                wrapped.Set(key, def);
        }
        doc = std::move(wrapped);
    }
    const auto* ns = doc.Find("namespace");
    if (!ns || !ns->IsString() || !valid_scope(ns->StringOrEmpty()))
        throw std::invalid_argument("Expected a valid nonempty namespace");
    document_selection result;
    result.name_space = ns->StringOrEmpty();
    std::string first_explicit_screen, first_inherited_screen, first_concrete_inherited, named_screen,
        named_explicit_screen;
    std::vector<std::string> screens, controls;
    for (const auto& [key, def] : doc.ObjectOrEmpty()) {
        const auto name = SplitName(key);
        if (key == "namespace" || !def.IsObject() || name.empty() || name.contains('/') ||
            name.starts_with('$'))
            continue;
        auto full = result.name_space + "." + name;
        std::unordered_set<std::string> visited{full};
        const auto type = effective_type(base, doc, result.name_space, key, def, visited);
        if (type == "animation")
            continue;
        if (type == "screen") {
            const auto* declared = def.Find("type");
            const bool explicit_screen = declared && declared->StringOrEmpty() == "screen";
            const bool named = name == "screen" || name == result.name_space + "_screen" ||
                               name == "in_" + result.name_space + "_screen" ||
                               (result.name_space == "settings" && name == "screen_controls_and_settings");
            auto& first = explicit_screen ? first_explicit_screen : first_inherited_screen;
            const bool helper = name == "base" || name.starts_with("base_") ||
                                name.ends_with("_base_screen") || name.ends_with("_base") ||
                                name.contains("_screen_base");
            if (first.empty() && !(explicit_screen && helper))
                first = full;
            if (!explicit_screen && !helper && first_concrete_inherited.empty())
                first_concrete_inherited = full;
            if (named && named_screen.empty())
                named_screen = full;
            if (named && explicit_screen && named_explicit_screen.empty())
                named_explicit_screen = full;
            screens.push_back(std::move(full));
        } else {
            controls.push_back(std::move(full));
        }
    }
    result.entries = std::move(screens);
    result.entries.insert(result.entries.end(), std::make_move_iterator(controls.begin()),
                          std::make_move_iterator(controls.end()));
    if (result.entries.empty())
        throw std::invalid_argument("No previewable controls found in the document");
    // A concrete namespace screen wins over helpers (including a locally declared base screen).
    // Otherwise prefer a literal type: screen over unrelated inherited templates.
    result.selected = !named_explicit_screen.empty()      ? named_explicit_screen
                      : !first_explicit_screen.empty()    ? first_explicit_screen
                      : !named_screen.empty()             ? named_screen
                      : !first_concrete_inherited.empty() ? first_concrete_inherited
                      : !first_inherited_screen.empty()   ? first_inherited_screen
                                                          : result.entries.front();
    // Put the automatic root at the top of the dropdown, then the other screens, then controls.
    if (auto it = std::ranges::find(result.entries, result.selected); it != result.entries.end())
        std::rotate(result.entries.begin(), it, it + 1);
    if (std::ranges::find(result.entries, preferred) != result.entries.end())
        result.selected = std::string(preferred);
    result.document = std::move(doc);
    return result;
}
}
