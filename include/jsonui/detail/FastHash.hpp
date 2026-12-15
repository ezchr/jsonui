#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace jsonui::detail {

// Hashes eight bytes per step. Control paths and instance keys are long and hashed for every
// control on every layout; std::hash walks them a byte at a time.
struct fast_string_hash {
    using is_transparent = void;

    std::size_t operator()(std::string_view text) const noexcept {
        std::uint64_t h = 0x9e3779b97f4a7c15ull ^ text.size();
        const char* p = text.data();
        std::size_t n = text.size();
        for (; n >= 8; p += 8, n -= 8) {
            std::uint64_t word;
            std::memcpy(&word, p, 8);
            h = (h ^ word) * 0xff51afd7ed558ccdull;
            h ^= h >> 32;
        }
        std::uint64_t tail = 0;
        std::memcpy(&tail, p, n);
        h = (h ^ tail) * 0xc4ceb9fe1a85ec53ull;
        h ^= h >> 29;
        return static_cast<std::size_t>(h);
    }

    std::size_t operator()(const std::string& text) const noexcept {
        return (*this)(std::string_view(text));
    }

    std::size_t operator()(const char* text) const noexcept {
        return (*this)(std::string_view(text));
    }
};

// A string view with its hash computed once. Sets of these take a control's key on every layout
// without hashing its (long) text again; lookups by plain text still work.
struct hashed_view {
    std::string_view text;
    std::size_t hash = 0;

    explicit hashed_view(std::string_view text) : text(text), hash(fast_string_hash{}(text)) {
    }

    hashed_view(std::string_view text, std::size_t hash) : text(text), hash(hash) {
    }
};

struct hashed_view_hash {
    using is_transparent = void;

    std::size_t operator()(const hashed_view& key) const noexcept {
        return key.hash;
    }

    std::size_t operator()(std::string_view text) const noexcept {
        return fast_string_hash{}(text);
    }
};

struct hashed_view_equal {
    using is_transparent = void;

    static std::string_view view(const hashed_view& key) noexcept {
        return key.text;
    }

    static std::string_view view(std::string_view text) noexcept {
        return text;
    }

    template <class A, class B> bool operator()(const A& a, const B& b) const noexcept {
        return view(a) == view(b);
    }
};

} // namespace jsonui::detail
