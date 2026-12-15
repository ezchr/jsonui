#pragma once
#include <jsonui/jsonui.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace jsonui::preview {
struct document_selection {
    value document;
    std::string name_space;
    std::string selected;
    std::vector<std::string> entries;
};

// Parse a complete document, named control fragment, single control, or controls array.
document_selection prepare_document(context& base, std::string_view source, std::string_view scope,
                                    std::string_view preferred = {});
}
