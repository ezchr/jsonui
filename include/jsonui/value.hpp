#pragma once
#include <concepts>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace jsonui::json {
class Value {
  public:
    enum class Type : uint8_t { Null, Bool, Number, String, Array, Object };

    Value() = default;

    explicit Value(bool v) : type(Type::Bool), boolean(v) {
    }

    explicit Value(double v) : type(Type::Number), number(v) {
    }

    template <std::integral T>
        requires(!std::same_as<T, bool>)
    explicit Value(T v) : Value(static_cast<double>(v)) {
        if constexpr (std::is_signed_v<T>)
            integer_ = static_cast<std::int64_t>(v);
        else if (static_cast<std::uintmax_t>(v) <= std::numeric_limits<std::int64_t>::max())
            integer_ = static_cast<std::int64_t>(v);
        else
            unsignedInteger_ = static_cast<std::uint64_t>(v);
    }

    explicit Value(std::string v) : type(Type::String), string(std::move(v)) {
    }

    explicit Value(const char* v) : type(Type::String), string(v) {
    }

    static Value MakeLiteralString(std::string text) {
        Value value(std::move(text));
        value.literalString_ = true;
        return value;
    }

    static Value MakeArray() {
        Value j;
        j.type = Type::Array;
        return j;
    }

    static Value MakeObject() {
        Value j;
        j.type = Type::Object;
        return j;
    }

    Type type = Type::Null;
    bool boolean = false;

  private:
    bool literalString_ = false;

  public:
    double number = 0;
    std::string string;
    std::vector<Value> array;
    std::vector<std::pair<std::string, Value>> object;

    bool IsNull() const {
        return type == Type::Null;
    }

    bool IsBool() const {
        return type == Type::Bool;
    }

    bool IsNumber() const {
        return type == Type::Number;
    }

    std::optional<std::int64_t> Integer() const {
        if (IsNumber() && integer_ && static_cast<double>(*integer_) == number)
            return integer_;
        return std::nullopt;
    }

    std::optional<std::uint64_t> UnsignedInteger() const {
        if (IsNumber() && unsignedInteger_ && static_cast<double>(unsignedInteger_) == number)
            return unsignedInteger_;
        return std::nullopt;
    }

    bool IsString() const {
        return type == Type::String;
    }

    bool IsLiteralString() const {
        return IsString() && literalString_;
    }

    bool IsArray() const {
        return type == Type::Array;
    }

    bool IsObject() const {
        return type == Type::Object;
    }

    const Value* Find(std::string_view key) const;
    Value* Find(std::string_view key);

    bool Has(std::string_view key) const {
        return Find(key) != nullptr;
    }

    Value& Set(std::string_view key, Value value);
    bool Erase(std::string_view key);

    void Push(Value value) {
        array.push_back(std::move(value));
    }

    double NumberOr(double fallback) const {
        return type == Type::Number ? number : fallback;
    }

    bool BoolOr(bool fallback) const {
        return type == Type::Bool ? boolean : fallback;
    }

    std::string StringOr(const std::string& fallback) const {
        return type == Type::String ? string : fallback;
    }

    static bool Parse(std::string_view text, Value& out, std::string& error);
    std::string Dump(int indent = -1) const;

  private:
    std::optional<std::int64_t> integer_;
    std::uint64_t unsignedInteger_ = 0;
};
}
