#include "BrArchive.hpp"
#include "jsonui/detail/FileIo.hpp"
#include "jsonui/detail/JsonUi.hpp"
#include "jsonui/detail/UiExpr.hpp"
#include "jsonui/detail/UiReference.hpp"
#include <deque>
#include <optional>
#include <stdexcept>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>

namespace fs = std::filesystem;

namespace jsonui::engine {
namespace reference {
std::string SplitName(const std::string& key, std::string* ref) {
    const size_t at = key.find('@');
    if (at == std::string::npos) {
        if (ref)
            ref->clear();
        return key;
    }
    if (ref)
        *ref = key.substr(at + 1);
    return key.substr(0, at);
}

}

using reference::SplitName;

namespace {
using ArchivedUi = std::unordered_map<std::string, std::string>;

bool ReadUiArchive(const fs::path& path, const std::string& prefix, ArchivedUi& files) {
    const auto archive = BrArchive::Open(path);
    if (!archive)
        return false;
    ArchivedUi entries;
    for (const auto& [name, entry] : archive->Entries()) {
        if (name.ends_with(".json") && !archive->Read(entry, entries[prefix + name]))
            return false;
    }
    files.merge(entries);
    return true;
}

std::string ElementName(const json::Value& element) {
    if (element.IsObject() && !element.object.empty())
        return SplitName(element.object[0].first);
    return {};
}

bool Equal(const json::Value& a, const json::Value& b) {
    if (a.type != b.type)
        return false;
    switch (a.type) {
    case json::Value::Type::Null:
        return true;
    case json::Value::Type::Bool:
        return a.boolean == b.boolean;
    case json::Value::Type::Number:
        return a.number == b.number && a.Integer() == b.Integer() &&
               a.UnsignedInteger() == b.UnsignedInteger();
    case json::Value::Type::String:
        return a.string == b.string;
    case json::Value::Type::Array:
        return a.array.size() == b.array.size() &&
               std::equal(a.array.begin(), a.array.end(), b.array.begin(), Equal);
    case json::Value::Type::Object:
        if (a.object.size() != b.object.size())
            return false;
        for (const auto& [key, v] : a.object) {
            auto* other = b.Find(key);
            if (!other || !Equal(v, *other))
                return false;
        }
        return true;
    }
    return false;
}

struct ArrayEntry {
    std::optional<std::size_t> original;
    const json::Value* payload = nullptr;
};

struct ArrayEdit {
    std::string name;
    std::vector<ArrayEntry> entries;
};

void ApplyModification(const json::Value& def, const json::Value& mod, std::vector<ArrayEdit>& edits) {
    const auto* arrayName = mod.Find("array_name");
    const auto* controlName = mod.Find("control_name");
    const bool namedControl = controlName && controlName->IsString();
    const auto* operation = mod.Find("operation");
    if (!operation || !operation->IsString())
        return;
    auto name = arrayName ? arrayName->StringOr("") : std::string();
    if (name.empty()) {
        if (!namedControl)
            return;
        name = "controls";
    }
    const std::string& op = operation->string;
    const auto* payload = mod.Find("value");
    const bool insert =
        op == "insert_back" || op == "insert_front" || op == "insert_before" || op == "insert_after";
    if ((insert || op == "replace") && (!payload || payload->IsNull()))
        return;
    const auto* array = def.Find(name);
    if ((!array || !array->IsArray()) && op != "insert_back" && op != "insert_front")
        return;
    auto edit = std::ranges::find(edits, name, &ArrayEdit::name);
    if (edit == edits.end()) {
        ArrayEdit initial{name, {}};
        if (array && array->IsArray()) {
            initial.entries.reserve(array->array.size());
            for (std::size_t index = 0; index < array->array.size(); ++index)
                initial.entries.push_back({index, nullptr});
        }
        edits.push_back(std::move(initial));
        edit = std::prev(edits.end());
    }
    auto& elements = edit->entries;
    const auto match = [&](const json::Value& element, const json::Value& selector) {
        if (selector.IsString())
            return ElementName(element) == SplitName(selector.string);
        if (selector.IsArray())
            return std::ranges::any_of(selector.array, [&](const auto& value) {
                return Equal(element, value);
            });
        return selector.IsObject() && std::ranges::any_of(selector.object, [&](const auto& member) {
                   const auto& [key, value] = member;
                   if (key == "control_name" && name == "controls")
                       return value.IsString() && ElementName(element) == SplitName(value.string);
                   const auto* actual = element.Find(key);
                   return actual && Equal(*actual, value);
               });
    };
    const auto find = [&](const json::Value& selector) -> size_t {
        // Select against the source array even after earlier edits change the output positions.
        if (!array || !array->IsArray())
            return elements.size();
        const auto first = std::ranges::find_if(array->array, [&](const auto& value) {
            return match(value, selector);
        });
        if (first == array->array.end())
            return elements.size();
        const auto index = static_cast<std::size_t>(first - array->array.begin());
        const auto entry = std::ranges::find(elements, std::optional(index), &ArrayEntry::original);
        return static_cast<std::size_t>(entry - elements.begin());
    };
    json::Value where;
    if (namedControl)
        where = *controlName;
    else if (const auto* w = mod.Find("where"))
        where = *w;
    else if (const auto* w = mod.Find("binding_name")) {
        where = json::Value::MakeObject();
        where.Set("binding_name", *w);
    } else if (const auto* w = mod.Find("name"))
        where = *w;
    if (op == "insert_front" || op == "insert_back") {
        auto at = op == "insert_front" ? elements.begin() : elements.end();
        elements.insert(at, {std::nullopt, payload});
        return;
    }
    const auto selected = find(where);
    if (op == "move_front" || op == "move_back" || op == "move_before" || op == "move_after" ||
        op == "swap") {
        const bool atEnd = op == "move_back";
        const bool atFront = op == "move_front";
        size_t moving = selected;
        if (moving == elements.size() && where.IsNull() && (atFront || atEnd) && payload &&
            (!payload->IsArray() || !payload->array.empty())) {
            const auto& v = payload->IsArray() ? payload->array.front() : *payload;
            if (name == "controls" && v.IsObject() && !v.object.empty())
                moving = find(json::Value(ElementName(v)));
            else
                moving = find(v);
        }
        if (moving == elements.size())
            return;
        auto anchor = atFront ? 0 : elements.size();
        if (!atFront && !atEnd) {
            const auto* target = mod.Find("target_control");
            if (!target || !target->IsString())
                target = mod.Find("target");
            if (!target)
                target = mod.Find("target_control_name");
            if (!target)
                return;
            anchor = find(*target);
            if (anchor == elements.size() || anchor == moving)
                return;
            if (op == "swap") {
                std::swap(elements[moving], elements[anchor]);
                return;
            }
            if (op == "move_after")
                ++anchor;
        }
        auto entry = std::move(elements[moving]);
        elements.erase(elements.begin() + static_cast<std::ptrdiff_t>(moving));
        if (moving < anchor)
            --anchor;
        elements.insert(elements.begin() + static_cast<std::ptrdiff_t>(anchor), std::move(entry));
        return;
    }
    auto anchor = selected;
    if (anchor == elements.size())
        return;
    if (op == "remove") {
        elements.erase(elements.begin() + static_cast<std::ptrdiff_t>(anchor));
        return;
    }
    if (op == "replace") {
        elements[anchor] = {std::nullopt, payload};
        return;
    }
    if (op == "insert_after")
        ++anchor;
    else if (op != "insert_before")
        return;
    elements.insert(elements.begin() + static_cast<std::ptrdiff_t>(anchor), {std::nullopt, payload});
}

void ApplyModifications(json::Value& def, const json::Value& mods) {
    std::vector<ArrayEdit> edits;
    for (const auto& mod : mods.array)
        ApplyModification(def, mod, edits);
    for (const auto& [name, elements] : edits) {
        const auto* original = def.Find(name);
        auto result = json::Value::MakeArray();
        for (const auto& entry : elements) {
            if (entry.original) {
                result.Push(original->array[*entry.original]);
            } else if (entry.payload->IsArray()) {
                const auto& values = entry.payload->array;
                result.array.insert(result.array.end(), values.begin(), values.end());
            } else {
                result.Push(*entry.payload);
            }
        }
        def.Set(name, std::move(result));
    }
}

void MergeUiObject(json::Value& target, const json::Value& overlay, std::size_t packPriority) {
    const bool hasUv = overlay.Find("uv") || overlay.Find("uv_size");
    for (const auto& [key, value] : overlay.object) {
        if (key == "modifications" || value.IsNull())
            continue;
        if (key == "texture" && hasUv) {
            // Keep the pack's texture candidate until the control has resolved its UV properties.
            target.Set(std::string(reference::packedTexturePrefix) + std::to_string(packPriority), value);
            continue;
        }
        auto* current = target.Find(key);
        if (current && current->IsObject() && value.IsObject())
            MergeUiObject(*current, value, packPriority);
        else
            target.Set(key, value);
    }
}

json::Value* FindNestedControl(json::Value& control, std::string_view path) {
    auto* current = &control;
    for (;;) {
        const auto slash = path.find('/');
        const auto name = path.substr(0, slash);
        auto* children = current->Find("controls");
        if (!children || !children->IsArray())
            return nullptr;

        current = nullptr;
        for (auto& child : children->array) {
            if (!child.IsObject() || child.object.empty())
                continue;
            auto first =
                std::ranges::min_element(child.object, {}, &decltype(child.object)::value_type::first);
            const std::string_view key = first->first;
            if (key.substr(0, key.find('@')) == name) {
                current = &first->second;
                break;
            }
        }
        if (!current || slash == std::string_view::npos)
            return current;
        path.remove_prefix(slash + 1);
    }
}
}

uint64_t UiLibrary::Stamp(const std::string& path) {
    std::error_code ec;
    const auto time = fs::last_write_time(path, ec);
    if (ec)
        return 0;
    const uint64_t size = static_cast<uint64_t>(fs::file_size(path, ec));
    return static_cast<uint64_t>(time.time_since_epoch().count()) * 1315423911ull ^ size;
}

void UiLibrary::SetRoots(std::vector<std::string> r) {
    roots = std::move(r);
    packRoots = false;
}

void UiLibrary::SetPackRoots(std::vector<std::string> r) {
    roots = std::move(r);
    packRoots = true;
}

bool UiLibrary::Scan() {
    files.clear();
    namespaces.clear();
    parentLibrary.reset();
    documents.clear();
    archivedGlobals.assign(roots.size(), {});
    globals.clear();
    globalsLoaded = false;
    globalsPath.clear();
    problems.clear();
    stamps.clear();
    watched.clear();

    struct PackSource {
        fs::path canonicalRoot;
        ArchivedUi archived;
        std::vector<std::string> discovered;
    };

    std::vector<PackSource> sources(roots.size());
    std::map<std::string, std::string> registered;
    bool hasManifest = false;
    const auto withinPack = [&](const PackSource& source, const fs::path& path) {
        std::error_code ec;
        const auto canonical = fs::weakly_canonical(path, ec);
        if (ec)
            return false;
        const auto relative = canonical.lexically_relative(source.canonicalRoot);
        if (!relative.empty() && *relative.begin() != "..")
            return true;
        problems.push_back(path.string() + ": path escapes resource pack");
        return false;
    };
    const auto read = [&](const PackSource& source, const fs::path& path, const std::string& rel,
                          std::string& text) {
        std::error_code ec;
        if (fs::is_regular_file(path, ec))
            return withinPack(source, path) && file::Read(path, text);
        if (const auto item = source.archived.find(rel); item != source.archived.end()) {
            text = item->second;
            return true;
        }
        return false;
    };
    for (std::size_t r = 0; r < roots.size(); ++r) {
        auto& source = sources[r];
        const fs::path root(roots[r]);
        const fs::path ui = packRoots ? root / "ui" : root;
        std::error_code ec;
        if (!fs::is_directory(root, ec)) {
            problems.push_back(root.string() + ": pack directory not found");
            continue;
        }
        source.canonicalRoot = fs::canonical(root, ec);
        if (ec) {
            problems.push_back(root.string() + ": cannot resolve pack directory");
            continue;
        }
        watched.push_back(ui.string());
        auto& archived = source.archived;
        if (packRoots) {
            const auto directory = root / "__brarchive";
            const auto readArchive = [&](const fs::path& path, const std::string& prefix) {
                stamps.emplace_back(path.string(), Stamp(path.string()));
                if (fs::exists(path, ec) && withinPack(source, path) &&
                    !ReadUiArchive(path, prefix, archived))
                    problems.push_back(path.string() + ": invalid UI archive");
            };
            readArchive(directory / "ui.brarchive", "ui/");
            const auto sections = directory / "ui";
            stamps.emplace_back(sections.string(), Stamp(sections.string()));
            std::vector<fs::path> sectionArchives;
            if (fs::is_directory(sections, ec) && withinPack(source, sections)) {
                for (fs::directory_iterator it(sections, ec), end; !ec && it != end; it.increment(ec)) {
                    if (it->path().extension() == ".brarchive")
                        sectionArchives.push_back(it->path());
                }
            }
            std::ranges::sort(sectionArchives);
            for (const auto& path : sectionArchives)
                readArchive(path, "ui/" + path.stem().string() + "/");
            if (const auto item = archived.find("ui/_global_variables.json"); item != archived.end())
                archivedGlobals[r] = std::move(item->second);
        }
        auto& found = source.discovered;
        if (fs::is_directory(ui, ec)) {
            for (fs::recursive_directory_iterator it(ui, fs::directory_options::skip_permission_denied, ec),
                 end;
                 !ec && it != end; it.increment(ec)) {
                if (it->is_regular_file(ec) && it->path().extension() == ".json") {
                    const auto rel = fs::relative(it->path(), root, ec).generic_string();
                    if (!ec)
                        found.push_back(rel);
                }
            }
        }
        std::ranges::sort(found);
        const auto defs = ui / "_ui_defs.json";
        for (const auto& rel : found) {
            const auto path = (root / rel).string();
            stamps.emplace_back(path, Stamp(path));
        }
        if (!packRoots || (!fs::is_regular_file(defs, ec) && !archived.contains("ui/_ui_defs.json")))
            continue;
        hasManifest = true;
        json::Value manifest;
        std::string text, error;
        if (!read(source, defs, "ui/_ui_defs.json", text) || !json::Value::Parse(text, manifest, error)) {
            problems.push_back(defs.string() + ": invalid UI manifest " + error);
        } else if (const auto* list = manifest.Find("ui_defs"); list && list->IsArray()) {
            for (const auto& item : list->array) {
                if (!item.IsString())
                    continue;
                const fs::path p(item.string);
                const auto normalized = p.lexically_normal();
                if (p.is_absolute() || p.has_root_name() || item.string.contains('\\') ||
                    normalized.empty() || *normalized.begin() == "..") {
                    problems.push_back(defs.string() + ": unsafe ui_defs path " + item.string);
                    continue;
                }
                registered.try_emplace(normalized.generic_string(), defs.string());
            }
        } else {
            problems.push_back(defs.string() + ": expected ui_defs array");
        }
    }

    if (!hasManifest) {
        for (const auto& source : sources) {
            for (const auto& rel : source.discovered)
                registered.try_emplace(rel);
            for (const auto& [rel, data] : source.archived)
                registered.try_emplace(rel);
        }
    }
    std::unordered_map<std::string, std::string> fileNamespaces;
    std::unordered_set<std::string> available;
    const auto manifestPath = packRoots ? "ui/_ui_defs.json" : "_ui_defs.json";
    const auto globalsFile = packRoots ? "ui/_global_variables.json" : "_global_variables.json";
    for (size_t r = roots.size(); r-- > 0;) {
        const auto& source = sources[r];
        if (source.canonicalRoot.empty())
            continue;
        const fs::path root(roots[r]);
        std::error_code ec;
        for (const auto& [rel, origin] : registered) {
            if (rel == manifestPath || rel == globalsFile)
                continue;
            const auto path = root / rel;
            const bool loose = fs::is_regular_file(path, ec);
            const auto name = path.string();
            if ((loose || hasManifest) &&
                !std::binary_search(source.discovered.begin(), source.discovered.end(), rel))
                stamps.emplace_back(name, Stamp(name));
            if (!loose && !source.archived.contains(rel))
                continue;
            available.insert(rel);
            json::Value doc;
            std::string text, error;
            if (!read(source, path, rel, text) || !json::Value::Parse(text, doc, error) || !doc.IsObject()) {
                problems.push_back(name + ": invalid UI document " + error);
                continue;
            }
            const auto* declaredNamespace = doc.Find("namespace");
            std::string ns;
            if (packRoots) {
                auto [resource, firstLayer] = fileNamespaces.try_emplace(rel);
                if (firstLayer) {
                    if (!declaredNamespace || declaredNamespace->IsNull())
                        resource->second = "_root";
                    else if (declaredNamespace->IsString())
                        resource->second = declaredNamespace->string;
                    else if (declaredNamespace->IsBool())
                        resource->second = declaredNamespace->boolean ? "true" : "false";
                } else if (declaredNamespace && declaredNamespace->IsObject()) {
                    resource->second.clear();
                }
            } else {
                if (declaredNamespace && declaredNamespace->IsString())
                    ns = declaredNamespace->string;
                if (ns.empty()) {
                    const auto inherited = fileNamespaces.find(rel);
                    if (inherited == fileNamespaces.end())
                        continue;
                    ns = inherited->second;
                }
                fileNamespaces[rel] = ns;
            }
            documents.push_back(std::move(doc));
            files.push_back({rel, name, r, loose ? Stamp(name) : 0, ns, &documents.back()});
        }
    }
    if (hasManifest) {
        for (const auto& [rel, origin] : registered)
            if (rel != manifestPath && rel != globalsFile && !available.contains(rel))
                problems.push_back(origin + ": missing " + rel);
    }
    // The client queues the sorted resource paths, with the pack order inside each path.
    if (packRoots) {
        std::ranges::stable_sort(files, {}, &File::rel);
        for (auto& file : files)
            file.ns = fileNamespaces.at(file.rel);
    }
    for (size_t i = 0; i < files.size(); i++)
        namespaces[files[i].ns].files.push_back(i);
    if (packRoots)
        RegisterPackDefinitions();
    return !files.empty();
}

bool UiLibrary::Changed() const {
    for (const auto& s : stamps)
        if (Stamp(s.first) != s.second)
            return true;
    size_t count = 0;
    size_t expected = 0;
    for (const auto& [path, stamp] : stamps) {
        if (stamp == 0 || fs::path(path).extension() != ".json")
            continue;
        for (const auto& root : watched) {
            auto rel = fs::path(path).lexically_relative(fs::path(root));
            if (!rel.empty() && *rel.begin() != "..") {
                ++expected;
                break;
            }
        }
    }
    for (const std::string& root : watched) {
        std::error_code ec;
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec),
             end;
             !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec) && it->path().extension() == ".json")
                count++;
    }
    return count != expected;
}

const Vars& UiLibrary::GlobalVariables() {
    if (!globalsLoaded) {
        globalsLoaded = true;
        for (size_t r = roots.size(); r-- > 0;) {
            const std::string path =
                (fs::path(roots[r]) / (packRoots ? "ui/_global_variables.json" : "_global_variables.json"))
                    .string();
            std::string text;
            std::error_code ec;
            if (fs::exists(path, ec)) {
                if (!file::Read(path, text))
                    continue;
            } else if (r < archivedGlobals.size()) {
                text = archivedGlobals[r];
                if (text.empty())
                    continue;
            } else
                continue;
            json::Value root;
            std::string error;
            if (!json::Value::Parse(text, root, error)) {
                problems.push_back(path + ": " + error);
                continue;
            }
            for (const auto& member : root.object)
                if (!member.first.empty() && member.first[0] == '$') {
                    std::string name = member.first;
                    const size_t bar = name.find('|');
                    const bool onlyDefault = bar != std::string::npos && name.substr(bar + 1) == "default";
                    if (onlyDefault && !member.second.IsNull())
                        globals.insert_or_assign(name, member.second);
                    if (bar != std::string::npos)
                        name = name.substr(0, bar);
                    if (!onlyDefault || !globals.contains(name))
                        globals[name] = member.second;
                }
        }
        if (globalsObserver)
            globalsObserver(globals);
    }
    return globals;
}

void UiLibrary::LoadPackResource(std::vector<Def>& records, std::span<const File> layers) {
    std::map<std::string, Def, std::less<>> definitions;
    for (const auto& file : layers) {
        const auto index = static_cast<std::size_t>(&file - files.data());
        const auto& nsName = file.ns;
        const auto& doc = *file.document;

        // Unqualified overlay keys resolve against the definitions from the preceding pack.
        std::unordered_map<std::string, Def*> aliases;
        for (auto& [key, def] : definitions)
            aliases.insert_or_assign(SplitName(key), &def);

        using Member = decltype(doc.object)::value_type;
        std::vector<const Member*> members;
        for (const auto& member : doc.object) {
            if (member.first != "namespace" && member.second.IsObject())
                members.push_back(&member);
        }
        std::ranges::sort(members, {}, [](const Member* member) -> const std::string& {
            return member->first;
        });

        struct PendingArrayEdit {
            json::Value* root;
            const json::Value* modifications;
            std::string_view path;
            std::size_t depth;
        };

        std::vector<PendingArrayEdit> pending;
        std::unordered_map<Def*, json::Value*> edited;
        const auto writable = [&](Def& def) {
            auto [entry, inserted] = edited.try_emplace(&def, nullptr);
            if (inserted) {
                documents.push_back(*def.json);
                entry->second = &documents.back();
                def.json = entry->second;
                def.sourceFile = index;
            }
            return entry->second;
        };

        for (const auto* member : members) {
            const auto& [key, value] = *member;
            if (definitionFilter && !definitionFilter(nsName, file.rel, SplitName(key)))
                continue;
            const std::string_view path = key;
            const auto slash = path.find('/');
            const bool nested = &file != &layers.front() && slash != std::string_view::npos;
            const auto alias = aliases.find(std::string(path.substr(0, slash)));
            Def* def = alias == aliases.end() ? nullptr : alias->second;
            if (!def && !nested) {
                const auto existing = definitions.find(key);
                if (existing != definitions.end())
                    def = &existing->second;
            }
            if (!def) {
                if (!nested)
                    definitions.emplace(key, Def{&value, key, nsName, index});
                continue;
            }

            auto* root = writable(*def);
            auto* target = nested ? FindNestedControl(*root, path.substr(slash + 1)) : root;
            if (!target)
                continue;
            if (!target->IsObject()) {
                *target = value;
                continue;
            }

            MergeUiObject(*target, value, roots.size() - file.root);
            if (const auto* mods = value.Find("modifications"); mods && mods->IsArray()) {
                const auto depth = static_cast<std::size_t>(std::ranges::count(path, '/'));
                pending.push_back({root, mods, nested ? path.substr(slash + 1) : std::string_view{}, depth});
            }
        }

        // A parent's edits can remove or replace the control selected by a deeper path.
        std::ranges::stable_sort(pending, std::greater{}, &PendingArrayEdit::depth);
        for (const auto& edit : pending) {
            auto* target = edit.depth == 0 ? edit.root : FindNestedControl(*edit.root, edit.path);
            if (target)
                ApplyModifications(*target, *edit.modifications);
        }
    }

    for (auto it = definitions.rbegin(); it != definitions.rend(); ++it)
        records.push_back(std::move(it->second));
}

void UiLibrary::RegisterPackDefinitions() {
    std::vector<Def> definitions;
    const auto resources = std::span(files);
    for (std::size_t first = 0; first < resources.size();) {
        auto end = first + 1;
        while (end < resources.size() && resources[end].rel == resources[first].rel)
            ++end;
        LoadPackResource(definitions, resources.subspan(first, end - first));
        first = end;
    }

    using Name = std::pair<std::string, std::string>;

    struct InheritanceRecord {
        Name name;
        Name parent;
        const json::Value* properties;
        bool processed = false;
    };

    std::vector<InheritanceRecord> inheritance;
    inheritance.reserve(definitions.size());
    std::map<Name, std::vector<std::size_t>> candidates;
    for (const auto& definition : definitions) {
        std::string reference;
        Name name{definition.ns, SplitName(definition.key, &reference)};
        if (reference.starts_with('@'))
            reference.erase(0, 1);
        const auto dot = reference.find('.');
        Name parent{dot == std::string::npos || dot == 0 ? definition.ns : reference.substr(0, dot),
                    dot == std::string::npos ? reference : reference.substr(dot + 1)};
        candidates[name].push_back(inheritance.size());
        inheritance.push_back({std::move(name), std::move(parent), definition.json});
    }

    std::vector<std::size_t> visited(inheritance.size());
    for (std::size_t index = 0; index < inheritance.size(); ++index) {
        auto& root = inheritance[index];
        auto* current = &root;
        if (root.parent.second.empty())
            continue;

        root.processed = true;
        const std::size_t traversal = index + 1;
        visited[index] = traversal;
        json::Value assembled = *root.properties;
        while (current && !current->parent.second.empty()) {
            const auto group = candidates.find(current->parent);
            if (group == candidates.end())
                break;

            current = nullptr;
            for (const auto candidate : group->second) {
                if (visited[candidate] == traversal)
                    continue;
                visited[candidate] = traversal;
                const auto& parent = inheritance[candidate];
                for (const auto& [key, value] : parent.properties->object) {
                    if (!value.IsNull() && !assembled.Find(key))
                        assembled.Set(key, value);
                }
                // A parent whose properties are already resolved allows the next homonym to fill gaps.
                // Otherwise the loader follows its own parent chain.
                if (!parent.processed) {
                    current = &inheritance[candidate];
                    break;
                }
            }
        }

        if (assembled.object.size() != root.properties->object.size()) {
            documents.push_back(std::move(assembled));
            root.properties = &documents.back();
        }
    }

    for (std::size_t index = 0; index < definitions.size(); ++index) {
        auto& record = inheritance[index];
        auto& definition = definitions[index];
        // The published record carries properties only. A child reference cannot replay this inheritance.
        definition.resolvedJson = record.properties;
        auto& ns = namespaces.at(definition.ns);
        ns.defs.try_emplace(std::move(record.name.second), std::move(definition));
    }
    for (auto& [name, ns] : namespaces)
        ns.loaded = true;
}

void UiLibrary::LoadNamespace(const std::string& nsName, Namespace& ns,
                              std::span<const std::size_t> entries) {
    ns.loaded = true;
    for (const auto index : entries) {
        const File& file = files[index];
        if (!file.document)
            continue;
        for (const auto& member : file.document->object) {
            if (member.first == "namespace" || !member.second.IsObject())
                continue;
            const std::string name = SplitName(member.first);
            if (definitionFilter && !definitionFilter(nsName, file.rel, name))
                continue;
            if (name.contains('/')) {
                const size_t slash = name.find('/');
                auto& list = ns.nested[name.substr(0, slash)];
                const std::string rest = name.substr(slash + 1);
                auto existing = std::ranges::find_if(list, [&](const auto& e) {
                    return e.first == rest;
                });
                if (existing != list.end())
                    existing->second = &member.second;
                else
                    list.emplace_back(rest, &member.second);
                continue;
            }

            Def def{&member.second, member.first, nsName, index};
            const auto* mods = member.second.Find("modifications");
            const auto existing = ns.defs.find(name);
            const bool sameFile =
                existing != ns.defs.end() && file.rel == files[existing->second.sourceFile].rel;
            const bool canMerge = !file.replaceDefinitions && existing != ns.defs.end() &&
                                  (!member.first.contains('@') || member.first == existing->second.key);
            if (sameFile && (canMerge || (mods && mods->IsArray()))) {
                json::Value merged = *existing->second.json;
                MergeUiObject(merged, member.second, roots.size() - file.root);
                if (mods && mods->IsArray())
                    ApplyModifications(merged, *mods);
                documents.push_back(std::move(merged));
                def.json = &documents.back();
                def.key = existing->second.key;
            } else if (mods && mods->IsArray() && existing != ns.defs.end()) {
                json::Value patched = *existing->second.json;
                ApplyModifications(patched, *mods);
                for (const auto& prop : member.second.object)
                    if (prop.first != "modifications" && prop.first != "controls")
                        patched.Set(prop.first, prop.second);
                documents.push_back(std::move(patched));
                def.json = &documents.back();
                def.key = existing->second.key;
            } else if (canMerge) {
                json::Value merged = *existing->second.json;
                for (const auto& prop : member.second.object)
                    merged.Set(prop.first, prop.second);
                documents.push_back(std::move(merged));
                def.json = &documents.back();
                def.key = existing->second.key;
            }
            ns.defs[name] = def;
        }
    }
}

std::shared_ptr<UiLibrary> UiLibrary::WithDocument(std::shared_ptr<UiLibrary> base, json::Value document) {
    const auto* nsValue = document.Find("namespace");
    if (!nsValue || !nsValue->IsString() || nsValue->string.empty())
        throw std::invalid_argument("jsonui: document requires a namespace");
    const auto ns = nsValue->string;
    auto result = std::make_shared<UiLibrary>();
    if (base) {
        result->roots = base->roots;
        result->files = base->files;
        result->namespaces = base->namespaces;
        result->globals = base->GlobalVariables();
        result->packRoots = base->packRoots;
        result->parentLibrary = std::move(base);
    }
    result->globalsLoaded = true;
    result->documents.push_back(std::move(document));
    auto& space = result->namespaces[ns];
    space.files.push_back(result->files.size());
    result->files.push_back({"<editor>", "<editor>", 0, 0, ns, &result->documents.back(), true});
    if (result->packRoots) {
        const auto& editor = result->documents.back();
        const bool shadowsPackDefinition = std::ranges::any_of(editor.object, [&](const auto& member) {
            return member.first != "namespace" && member.second.IsObject() &&
                   space.defs.contains(SplitName(member.first));
        });
        if (shadowsPackDefinition) {
            for (auto& [name, nameSpace] : result->namespaces)
                for (auto& [id, def] : nameSpace.defs)
                    def.resolvedJson = nullptr;
        }
        result->LoadNamespace(ns, space, std::span(space.files).last(1));
    } else {
        space.loaded = false;
        space.defs.clear();
        space.nested.clear();
    }
    return result;
}

std::vector<std::string> UiLibrary::References() {
    std::vector<std::string> result;
    for (auto& [name, ns] : namespaces) {
        if (!ns.loaded)
            LoadNamespace(name, ns, ns.files);
        for (const auto& [id, def] : ns.defs)
            result.push_back(name + "." + id);
    }
    std::ranges::sort(result);
    return result;
}

bool UiLibrary::DefinedBefore(const std::string& ns, size_t root) const {
    auto it = namespaces.find(ns);
    if (it == namespaces.end())
        return false;
    for (const size_t index : it->second.files)
        if (files[index].root < root)
            return true;
    return false;
}

const UiLibrary::Def* UiLibrary::Find(const std::string& ns, const std::string& name) {
    auto it = namespaces.find(ns);
    if (it == namespaces.end())
        return nullptr;
    if (!it->second.loaded)
        LoadNamespace(ns, it->second, it->second.files);
    auto def = it->second.defs.find(name);
    return def == it->second.defs.end() ? nullptr : &def->second;
}

const std::unordered_map<std::string, std::vector<std::pair<std::string, const json::Value*>>>*
UiLibrary::Nested(const std::string& ns) {
    auto it = namespaces.find(ns);
    if (it == namespaces.end())
        return nullptr;
    if (!it->second.loaded)
        LoadNamespace(ns, it->second, it->second.files);
    return it->second.nested.empty() ? nullptr : &it->second.nested;
}

}
