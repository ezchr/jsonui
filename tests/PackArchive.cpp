#ifdef NDEBUG
#undef NDEBUG
#endif
#include "archive_fixture.hpp"
#include <jsonui/detail/JsonUi.hpp>

#include <cassert>
#include <chrono>

namespace fs = std::filesystem;

namespace {
struct TempDirectory {
    fs::path path = fs::temp_directory_path() /
                    ("jsonui-pack-archive-" +
                     std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));

    TempDirectory() { fs::create_directory(path); }
    ~TempDirectory() {
        std::error_code error;
        fs::remove_all(path, error);
    }
};
}

int main() {
    TempDirectory temp;
    const auto base = temp.path / "base";
    const auto overlay = temp.path / "overlay";
    const auto archiveDir = base / "__brarchive";
    const auto mainArchive = archiveDir / "ui.brarchive";
    const auto sectionArchive = archiveDir / "ui" / "section.brarchive";
    fs::create_directories(sectionArchive.parent_path());
    fs::create_directories(overlay / "ui");
    fs::create_directories(base / "ui");
    write_archive(mainArchive, {
        {"_ui_defs.json", R"({"ui_defs":["ui/screen.json","ui/section/widget.json","ui/local.json"]})"},
        {"_global_variables.json", R"({"$title":"Archived global"})"},
        {"Screen.json", R"({"namespace":"archive","screen":{"type":"panel","size":[30,20]}})"},
        {"local.json", R"({"namespace":"archive","local_archived":{"type":"panel"}})"},
        {"unlisted.json", R"({"namespace":"archive","unlisted":{"type":"panel"}})"},
    });
    write_archive(sectionArchive, {
        {"widget.json", R"({"namespace":"archive","widget":{"type":"label","text":"$title"}})"},
    });
    std::ofstream(base / "ui" / "local.json") << R"({"namespace":"archive","local":{"type":"panel"}})";
    std::ofstream(overlay / "ui" / "screen.json") << R"({"screen":{"size":[90,50]}})";

    jsonui::engine::UiLibrary library;
    library.SetPackRoots({overlay.string(), base.string()});
    assert(library.Scan());
    assert(library.Problems().empty());
    assert(!library.Changed());
    assert((library.References() == std::vector<std::string>{"archive.local", "archive.screen", "archive.widget"}));
    const auto* screen = library.Find("archive", "screen");
    assert(screen);
    assert(screen->json->Find("type")->StringOrEmpty() == "panel");
    assert(screen->json->Find("size")->ArrayOrEmpty().at(0).NumberOr() == 90);
    assert(library.GlobalVariables().at("$title").StringOrEmpty() == "Archived global");

    std::ofstream(sectionArchive, std::ios::binary | std::ios::trunc) << "invalid archive";
    assert(library.Changed());
    assert(library.Scan());
    assert(!library.Find("archive", "widget"));
    assert(!library.Problems().empty());
}
