#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>

inline void write_archive(const std::filesystem::path& path,
                          std::initializer_list<std::pair<std::string_view, std::string_view>> entries) {
    std::string bytes(16 + 256 * entries.size(), '\0');
    bytes.replace(0, 8, "\x7d\x27\x25\xb1\xa0\x52\x70\x26");
    const auto write_le32 = [&](size_t at, uint32_t number) {
        for (unsigned shift = 0; shift < 32; shift += 8)
            bytes[at++] = static_cast<char>(number >> shift);
    };
    write_le32(8, static_cast<uint32_t>(entries.size()));
    write_le32(12, 1);
    size_t entry = 16;
    uint32_t offset = 0;
    for (const auto& [name, data] : entries) {
        bytes[entry] = static_cast<char>(name.size());
        bytes.replace(entry + 1, name.size(), name);
        write_le32(entry + 248, offset);
        write_le32(entry + 252, static_cast<uint32_t>(data.size()));
        bytes.append(data);
        offset += static_cast<uint32_t>(data.size());
        entry += 256;
    }
    std::ofstream(path, std::ios::binary) << bytes;
}
