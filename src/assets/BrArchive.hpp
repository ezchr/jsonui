#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace jsonui::engine {
class BrArchive {
  public:
    static std::optional<BrArchive> Open(const std::filesystem::path& path) {
        std::error_code error;
        const auto size = std::filesystem::file_size(path, error);
        std::ifstream in(path, std::ios::binary);
        std::array<char, 16> header;
        if (error || size < header.size() || size > std::numeric_limits<std::streamoff>::max() ||
            !in.read(header.data(), header.size()))
            return {};
        constexpr std::string_view magic = "\x7d\x27\x25\xb1\xa0\x52\x70\x26";
        if (!std::equal(magic.begin(), magic.end(), header.begin()) || ReadLe32(header.data() + 12) != 1)
            return {};
        constexpr size_t entrySize = 256;
        constexpr size_t offsetField = 248;
        const auto count = ReadLe32(header.data() + 8);
        if (count > (size - header.size()) / entrySize)
            return {};
        const uintmax_t payloadStart = header.size() + uintmax_t(count) * entrySize;
        const auto payloadSize = size - payloadStart;

        BrArchive archive(path);
        std::array<char, entrySize> entry;
        for (uint32_t i = 0; i < count; ++i) {
            if (!in.read(entry.data(), entry.size()))
                return {};
            const auto length = static_cast<unsigned char>(entry.front());
            if (length == 0 || length >= offsetField)
                return {};
            const std::string_view name(entry.data() + 1, length);
            const auto offset = ReadLe32(entry.data() + offsetField);
            const auto lengthBytes = ReadLe32(entry.data() + offsetField + 4);
            if (offset > payloadSize || lengthBytes > payloadSize - offset || name == ".." || name == "." ||
                name.find_first_of("/\\:") != name.npos || name.contains('\0'))
                return {};
            if (!archive.entries_.emplace(name, Entry{payloadStart + offset, lengthBytes}).second)
                return {};
        }
        return archive;
    }

    struct Entry {
        uintmax_t offset;
        uint32_t size;
    };

    const std::unordered_map<std::string, Entry>& Entries() const {
        return entries_;
    }

    bool Read(const Entry& entry, std::string& out, size_t limit = 16u * 1024u * 1024u) const {
        if (entry.size > limit)
            return false;
        std::ifstream in(path_, std::ios::binary);
        out.resize(entry.size);
        if (!in.seekg(static_cast<std::streamoff>(entry.offset)) || !in.read(out.data(), out.size())) {
            out.clear();
            return false;
        }
        return true;
    }

  private:
    explicit BrArchive(std::filesystem::path path) : path_(std::move(path)) {
    }

    static uint32_t ReadLe32(const char* bytes) {
        uint32_t result = 0;
        for (unsigned shift = 0; shift < 32; shift += 8)
            result |= uint32_t(static_cast<unsigned char>(*bytes++)) << shift;
        return result;
    }

    std::filesystem::path path_;
    std::unordered_map<std::string, Entry> entries_;
};
}
