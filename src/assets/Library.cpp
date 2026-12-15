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
std::string FoldAscii(std::string name) {
    for (auto& c : name)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c + ('a' - 'A'));
    return name;
}

void VisitSectionArchives(const fs::path& directory, const auto& visit) {
    std::error_code ec;
    for (fs::recursive_directory_iterator it(directory, fs::directory_options::skip_permission_denied, ec),
         end;
         !ec && it != end; it.increment(ec)) {
        std::error_code fileError;
        if (it->path().extension() == ".brarchive" && it->is_regular_file(fileError))
            visit(it->path());
    }
}

std::string ElementName(const json::Value& element) {
    if (element.IsObject() && !element.ObjectOrEmpty().empty())
        return SplitName(element.ObjectOrEmpty()[0].first);
    return {};
}

void ApplyModification(json::Value& def, const json::Value& mod) {
    const auto* arrayName = mod.Find("array_name");
    const auto* operation = mod.Find("operation");
    if (!operation || !operation->IsString())
        return;
    const std::string name = arrayName ? arrayName->StringOr("controls") : "controls";
    const std::string& op = operation->StringOrEmpty();
    auto* array = def.Find(name);
    if (!array || !array->IsArray()) {
        if (op != "insert_back" && op != "insert_front")
            return;
        def.Set(name, json::Value::MakeArray());
        array = def.Find(name);
    }
    auto& elements = array->As<json::Value::Array>();
    const auto match = [&](const json::Value& element, const json::Value& selector) {
        if (selector.IsString())
            return ElementName(element) == SplitName(selector.StringOrEmpty());
        if (!selector.IsObject() || selector.ObjectOrEmpty().empty())
            return false;
        for (const auto& [k, v] : selector.ObjectOrEmpty()) {
            if (k == "control_name" && name == "controls") {
                if (!v.IsString() || ElementName(element) != SplitName(v.StringOrEmpty()))
                    return false;
            } else {
                const auto* actual = element.Find(k);
                if (!actual || !actual->Equivalent(v))
                    return false;
            }
        }
        return true;
    };
    const auto find = [&](const json::Value& selector) -> size_t {
        for (size_t i = 0; i < elements.size(); ++i)
            if (match(elements[i], selector))
                return i;
        return elements.size();
    };
    json::Value where, target;
    if (const auto* w = mod.Find("where"))
        where = *w;
    else if (const auto* w = mod.Find("control_name"))
        where = *w;
    else if (const auto* w = mod.Find("binding_name")) {
        where = json::Value::MakeObject();
        where.Set("binding_name", *w);
    } else if (const auto* w = mod.Find("name"))
        where = *w;
    if (const auto* t = mod.Find("target"))
        target = *t;
    const auto* payload = mod.Find("value");
    std::vector<json::Value> values;
    if (payload) {
        if (payload->IsArray())
            values = payload->ArrayOrEmpty();
        else
            values.push_back(*payload);
    }
    if (op == "insert_front" || op == "insert_back") {
        auto at = op == "insert_front" ? elements.begin() : elements.end();
        elements.insert(at, values.begin(), values.end());
        return;
    }
    auto anchor = find(where);
    if (op == "move_front" || op == "move_back" || op == "move_before" || op == "move_after" ||
        op == "swap") {

        size_t moving = find(target);
        if (moving == elements.size() && !values.empty()) {
            const auto& v = values.front();
            if (name == "controls" && v.IsObject() && !v.ObjectOrEmpty().empty())
                moving = find(json::Value(ElementName(v)));
            else
                moving = find(v);
        }
        if (moving == elements.size()) {
            moving = anchor;
            if (const auto* t = mod.Find("target_control_name"))
                anchor = find(*t);
        }
        if (moving == elements.size())
            return;
        if (op == "swap") {
            if (anchor < elements.size())
                std::swap(elements[moving], elements[anchor]);
            return;
        }
        if (op == "move_front")
            anchor = 0;
        else if (op == "move_back")
            anchor = elements.size();
        else {
            if (anchor == elements.size() || anchor == moving)
                return;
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
    if (anchor == elements.size())
        return;
    if (op == "remove") {
        elements.erase(elements.begin() + static_cast<std::ptrdiff_t>(anchor));
        return;
    }
    if (op == "replace")
        elements.erase(elements.begin() + static_cast<std::ptrdiff_t>(anchor));
    else if (op == "insert_after")
        ++anchor;
    else if (op != "insert_before")
        return;
    elements.insert(elements.begin() + static_cast<std::ptrdiff_t>(anchor), values.begin(), values.end());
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
    globals.clear();
    archivedGlobals.assign(roots.size(), std::nullopt);
    globalsLoaded = false;
    globalsPath.clear();
    problems.clear();
    stamps.clear();
    watched.clear();
    watchedArchiveDirectories.clear();
    watchedJsonCount = 0;
    watchedArchiveCount = 0;

    std::unordered_map<std::string, std::string> fileNamespaces;
    std::vector<std::string> registered;
    std::unordered_set<std::string> registeredSet;
    const auto registerPath = [&](const std::string& rel) {
        if (registeredSet.insert(rel).second)
            registered.push_back(rel);
    };
    for (size_t r = roots.size(); r-- > 0;) {
        const fs::path root(roots[r]);
        const fs::path ui = packRoots ? root / "ui" : root;
        std::error_code ec;
        if (!fs::is_directory(root, ec)) {
            problems.push_back(root.string() + ": pack directory not found");
            continue;
        }
        const auto base = fs::weakly_canonical(root, ec);
        if (ec)
            continue;
        const auto withinPack = [&](const fs::path& path) {
            std::error_code canonicalError;
            const auto canonical = fs::weakly_canonical(path, canonicalError);
            const auto within = canonical.lexically_relative(base);
            return !canonicalError && !within.empty() && *within.begin() != "..";
        };
        watched.push_back(ui.string());
        std::vector<std::string> found;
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
        watchedJsonCount += found.size();
        std::unordered_set<std::string> loose(found.begin(), found.end());
        struct ArchiveMember {
            size_t archive;
            BrArchive::Entry entry;
        };
        std::vector<BrArchive> archives;
        std::unordered_map<std::string, ArchiveMember> members;
        if (packRoots) {
            const auto readArchive = [&](const fs::path& path, const std::string& prefix) {
                const auto name = path.string();
                stamps.emplace_back(name, Stamp(name));
                std::error_code archiveError;
                if (!fs::is_regular_file(path, archiveError))
                    return;
                if (!withinPack(path)) {
                    problems.push_back(name + ": path escapes resource pack");
                    return;
                }
                auto archive = BrArchive::Open(path);
                if (!archive) {
                    problems.push_back(name + ": invalid UI archive");
                    return;
                }
                for (const auto& [member, entry] : archive->Entries()) {
                    if (!member.ends_with(".json"))
                        continue;
                    const auto relative = prefix + member;
                    if (members.try_emplace(relative, ArchiveMember{archives.size(), entry}).second &&
                        !loose.contains(relative))
                        found.push_back(relative);
                }
                archives.push_back(std::move(*archive));
            };
            const auto archiveRoot = root / "__brarchive";
            readArchive(archiveRoot / "ui.brarchive", "ui/");
            const auto sections = archiveRoot / "ui";
            watchedArchiveDirectories.push_back(sections.string());
            VisitSectionArchives(sections, [&](const fs::path& path) {
                ++watchedArchiveCount;
                auto prefix = path.lexically_relative(archiveRoot);
                prefix.replace_extension();
                readArchive(path, prefix.generic_string() + '/');
            });
        }
        std::ranges::sort(found);
        // Bedrock's registry can use different casing from an actual file. Prefer exact
        // spelling, and permit a case-only match only when it is unambiguous.
        std::unordered_map<std::string, std::optional<std::string>> folded;
        for (const auto& path : found) {
            auto [it, inserted] = folded.try_emplace(FoldAscii(path), path);
            if (!inserted && it->second != path)
                it->second.reset();
        }
        const auto resolve = [&](const std::string& rel) -> std::optional<std::string> {
            std::error_code exactError;
            if (std::binary_search(found.begin(), found.end(), rel) ||
                fs::is_regular_file(root / rel, exactError))
                return rel;
            if (const auto it = folded.find(FoldAscii(rel)); it != folded.end())
                return it->second;
            return {};
        };
        const auto defs = ui / "_ui_defs.json";
        const auto global = ui / "_global_variables.json";
        const auto read = [&](const std::string& relative, std::string& out) {
            const auto path = root / relative;
            std::error_code fileError;
            if (fs::is_regular_file(path, fileError))
                return withinPack(path) && file::Read(path, out);
            const auto member = members.find(relative);
            return member != members.end() && archives[member->second.archive].Read(member->second.entry, out);
        };
        if (packRoots) {
            const auto member = members.find("ui/_global_variables.json");
            if (member != members.end()) {
                std::string text;
                if (archives[member->second.archive].Read(member->second.entry, text))
                    archivedGlobals[r] = std::move(text);
            }
        }
        for (const auto& rel : loose) {
            const auto path = (root / rel).string();
            stamps.emplace_back(path, Stamp(path));
        }
        std::vector<std::string> order;
        std::unordered_set<std::string> ordered;
        const auto add = [&](const std::string& path) {
            if (ordered.insert(path).second)
                order.push_back(path);
        };
        const auto manifestPath = packRoots ? resolve("ui/_ui_defs.json") : std::nullopt;
        if (packRoots) {
            for (const auto& rel : registered)
                add(rel);
            if (manifestPath) {
                json::Value manifest;
                std::string text, error;
                if (!read(*manifestPath, text) || !json::Value::Parse(text, manifest, error)) {
                    problems.push_back(defs.string() + ": " + error);
                } else if (const auto* list = manifest.Find("ui_defs"); list && list->IsArray()) {
                    for (const auto& item : list->ArrayOrEmpty()) {
                        if (!item.IsString())
                            continue;
                        const fs::path p(item.StringOrEmpty());
                        const auto normalized = p.lexically_normal();
                        if (p.is_absolute() || p.has_root_name() ||
                            item.StringOrEmpty().find_first_of("\\:") != std::string::npos ||
                            item.StringOrEmpty().contains('\0') ||
                            normalized.empty() || *normalized.begin() == "..") {
                            problems.push_back(defs.string() + ": unsafe ui_defs path " +
                                               item.StringOrEmpty());
                            continue;
                        }
                        auto rel = normalized.generic_string();
                        add(rel);
                        registerPath(rel);
                        if (!resolve(rel) && !fileNamespaces.contains(rel))
                            problems.push_back(defs.string() + ": missing " + rel);
                    }
                } else
                    problems.push_back(defs.string() + ": expected ui_defs array");
            }
        }

        if (!manifestPath)
            for (const auto& rel : found) {
                add(rel);
                if (packRoots)
                    registerPath(rel);
            }
        std::unordered_set<std::string> processed;
        for (const auto& rel : order) {
            const auto actual = resolve(rel);
            if (!actual || !processed.insert(*actual).second)
                continue;
            const auto path = root / *actual;
            if (FoldAscii(path.generic_string()) == FoldAscii(defs.generic_string()) ||
                FoldAscii(path.generic_string()) == FoldAscii(global.generic_string()))
                continue;
            if (!withinPack(path)) {
                problems.push_back(path.string() + ": path escapes resource pack");
                continue;
            }
            const auto name = path.string();
            if (!std::binary_search(found.begin(), found.end(), *actual))
                stamps.emplace_back(name, Stamp(name));
            json::Value doc;
            std::string text, error;
            if (!read(*actual, text) || !json::Value::Parse(text, doc, error) || !doc.IsObject()) {
                problems.push_back(name + ": invalid UI document " + error);
                continue;
            }
            std::string ns;
            if (const auto* n = doc.Find("namespace"); n && n->IsString())
                ns = n->StringOrEmpty();
            if (ns.empty()) {
                auto inherited = fileNamespaces.find(rel);
                if (inherited == fileNamespaces.end())
                    inherited = fileNamespaces.find(*actual);
                if (inherited == fileNamespaces.end())
                    continue;
                ns = inherited->second;
            }
            fileNamespaces[rel] = ns;
            fileNamespaces[*actual] = ns;
            documents.push_back(std::move(doc));
            files.push_back({rel, name, r, Stamp(name), ns, &documents.back()});
        }
    }
    for (size_t i = 0; i < files.size(); i++)
        namespaces[files[i].ns].files.push_back(i);
    return !files.empty();
}

bool UiLibrary::Changed() const {
    for (const auto& s : stamps)
        if (Stamp(s.first) != s.second)
            return true;
    size_t count = 0;
    for (const std::string& root : watched) {
        std::error_code ec;
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec),
             end;
             !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec) && it->path().extension() == ".json")
                count++;
    }
    if (count != watchedJsonCount)
        return true;
    size_t archiveCount = 0;
    for (const auto& directory : watchedArchiveDirectories)
        VisitSectionArchives(directory, [&](const fs::path&) { ++archiveCount; });
    return archiveCount != watchedArchiveCount;
}

const Vars& UiLibrary::GlobalVariables() {
    if (!globalsLoaded) {
        globalsLoaded = true;
        for (size_t r = roots.size(); r-- > 0;) {
            const std::string path =
                (fs::path(roots[r]) / (packRoots ? "ui/_global_variables.json" : "_global_variables.json"))
                    .string();
            std::string text;
            if (!file::Read(path, text)) {
                if (r >= archivedGlobals.size() || !archivedGlobals[r])
                    continue;
                text = *archivedGlobals[r];
            }
            json::Value root;
            std::string error;
            if (!json::Value::Parse(text, root, error)) {
                problems.push_back(path + ": " + error);
                continue;
            }
            for (const auto& member : root.ObjectOrEmpty())
                if (!member.first.empty() && member.first[0] == '$') {
                    std::string name = member.first;
                    const size_t bar = name.find('|');
                    const bool onlyDefault = bar != std::string::npos && name.substr(bar + 1) == "default";
                    if (bar != std::string::npos)
                        name = name.substr(0, bar);
                    if (!onlyDefault || !globals.contains(name))
                        globals[name] = member.second;
                }
        }
        for (const auto& [name, value] : nativeVars)
            globals.insert_or_assign(name, value);
        if (globalsObserver)
            globalsObserver(globals);
    }
    return globals;
}

void UiLibrary::LoadNamespace(const std::string& nsName, Namespace& ns) {
    ns.loaded = true;
    for (const size_t index : ns.files) {
        const File& file = files[index];
        if (!file.document)
            continue;
        const json::Value& doc = *file.document;
        for (const auto& member : doc.ObjectOrEmpty()) {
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
            Def def;
            def.json = &member.second;
            def.key = member.first;
            def.ns = nsName;
            const json::Value* mods = member.second.Find("modifications");
            auto existing = ns.defs.find(name);
            if (mods && mods->IsArray() && existing != ns.defs.end()) {
                json::Value patched = *existing->second.json;
                for (const json::Value& mod : mods->ArrayOrEmpty())
                    ApplyModification(patched, mod);
                for (const auto& prop : member.second.ObjectOrEmpty())
                    if (prop.first != "modifications" && prop.first != "controls")
                        patched.Set(prop.first, prop.second);
                documents.push_back(std::move(patched));
                def.json = &documents.back();
                def.key = existing->second.key;
            } else if (!file.replaceDefinitions && existing != ns.defs.end() &&
                       (!member.first.contains('@') || member.first == existing->second.key)) {

                json::Value merged = *existing->second.json;
                for (const auto& prop : member.second.ObjectOrEmpty())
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
    if (!nsValue || !nsValue->IsString() || nsValue->StringOrEmpty().empty())
        throw std::invalid_argument("jsonui: document requires a namespace");
    const auto ns = nsValue->StringOrEmpty();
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
    space.loaded = false;
    space.defs.clear();
    space.nested.clear();
    result->files.push_back({"<editor>", "<editor>", 0, 0, ns, &result->documents.back(), true});
    return result;
}

std::vector<std::string> UiLibrary::References() {
    std::vector<std::string> result;
    for (auto& [name, ns] : namespaces) {
        if (!ns.loaded)
            LoadNamespace(name, ns);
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
        LoadNamespace(ns, it->second);
    auto def = it->second.defs.find(name);
    return def == it->second.defs.end() ? nullptr : &def->second;
}

const std::unordered_map<std::string, std::vector<std::pair<std::string, const json::Value*>>>*
UiLibrary::Nested(const std::string& ns) {
    auto it = namespaces.find(ns);
    if (it == namespaces.end())
        return nullptr;
    if (!it->second.loaded)
        LoadNamespace(ns, it->second);
    return it->second.nested.empty() ? nullptr : &it->second.nested;
}

}
