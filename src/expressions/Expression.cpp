#include "jsonui/detail/UiExpr.hpp"

#include <bit>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <memory>
#include <optional>
#include <unordered_map>

namespace jsonui::engine {
namespace {
using Value = json::Value;
constexpr size_t max_source = 65536;
constexpr size_t max_instructions = 1024;
constexpr size_t max_depth = 64;
constexpr size_t max_strings = 1024 * 1024;

enum class Op {
    literal,
    binding,
    variable,
    positive,
    negate,
    logical_not,
    add,
    subtract,
    multiply,
    divide,
    modulo,
    equal,
    not_equal,
    less,
    less_equal,
    greater,
    greater_equal,
    logical_and,
    logical_or
};

struct Instruction {
    Op op;
    Value operand;
};

using Program = std::vector<Instruction>;

std::int32_t SignedBits(std::uint32_t bits) {
    return std::bit_cast<std::int32_t>(bits);
}

std::int32_t AsInteger(const Value& value) {
    if (const auto integer = value.Integer())
        return SignedBits(static_cast<std::uint32_t>(*integer));
    if (const auto integer = value.UnsignedInteger())
        return SignedBits(static_cast<std::uint32_t>(*integer));
    return value.IsBool() && value.boolean ? 1 : 0;
}

float AsFloat(const Value& value) {
    if (value.IsNumber())
        return static_cast<float>(value.number);
    return value.IsBool() && value.boolean ? 1.0f : 0.0f;
}

bool IsFloat(const Value& value) {
    return value.IsNumber() && !value.Integer() && !value.UnsignedInteger();
}

std::optional<std::int32_t> IntegerPrefix(std::string_view text) {
    const auto start = text.find_first_not_of(" \t\r\n\f\v");
    if (start == std::string_view::npos)
        return {};
    text.remove_prefix(start);
    if (text.starts_with('+') && text.size() > 1 && text[1] >= '0' && text[1] <= '9')
        text.remove_prefix(1);
    std::int32_t value;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    return parsed.ec == std::errc{} ? std::optional(value) : std::nullopt;
}

std::optional<Value> NumberPrefix(const std::string& token) {
    if (const auto integer = IntegerPrefix(token))
        return Value(*integer);
    errno = 0;
    char* end = nullptr;
    const auto* start = token.c_str();
    const float number = std::strtof(start, &end);
    if (end != start && errno != ERANGE)
        return Value(static_cast<double>(number));
    return {};
}

std::optional<bool> BooleanWord(std::string_view text) {
    if (text.size() < 2 || text.size() > 5)
        return {};
    char lower[5];
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        lower[i] = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    }
    const std::string_view word(lower, text.size());
    if (word == "true" || word == "yes")
        return true;
    if (word == "false" || word == "no")
        return false;
    return {};
}

std::string_view StringOperand(const Value& value) {
    if (value.IsString())
        return value.string.c_str();
    if (value.IsBool())
        return value.boolean ? "true" : "false";
    return {};
}

bool ExpressionTruthy(const Value& value) {
    if (value.IsString())
        return !StringOperand(value).empty();
    return Truthy(value);
}

bool token_char(char c) {
    constexpr std::string_view delimiters = "$()*+-/<=>%&|!";
    return c != '\0' && !std::isspace(static_cast<unsigned char>(c)) && !delimiters.contains(c);
}

class Compiler {
  public:
    explicit Compiler(std::string_view text) : text_(text) {
    }

    std::shared_ptr<const Program> compile() {
        if (text_.size() > max_source || !expression(0, 0))
            return {};
        space();

        while (pos_ < text_.size() && text_[pos_] == ')') {
            ++pos_;
            space();
        }
        if (pos_ != text_.size())
            return {};
        return std::make_shared<const Program>(std::move(program_));
    }

  private:
    struct Operator {
        std::string_view token;
        Op op;
        int precedence;
        bool word;
    };

    static constexpr Operator operators[] = {
        {"or", Op::logical_or, 1, true},   {"||", Op::logical_or, 1, false},
        {"and", Op::logical_and, 1, true}, {"&&", Op::logical_and, 2, false},
        {"==", Op::equal, 3, false},       {"!=", Op::not_equal, 3, false},
        {"<=", Op::less_equal, 3, false},  {">=", Op::greater_equal, 3, false},
        {"=", Op::equal, 3, false},        {"<", Op::less, 3, false},
        {">", Op::greater, 3, false},      {"+", Op::add, 4, false},
        {"-", Op::subtract, 4, false},     {"*", Op::multiply, 5, false},
        {"/", Op::divide, 5, false},       {"%", Op::modulo, 5, false}};
    std::string_view text_;
    size_t pos_ = 0;
    Program program_;

    void space() {
        while (pos_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[pos_])))
            ++pos_;
    }

    bool match(std::string_view token, bool word = false) {
        space();
        if (!text_.substr(pos_).starts_with(token))
            return false;
        const auto end = pos_ + token.size();
        if (word && end < text_.size() && token_char(text_[end]))
            return false;
        pos_ = end;
        return true;
    }

    bool emit(Op op, Value operand = {}) {
        if (program_.size() >= max_instructions)
            return false;
        program_.push_back({op, std::move(operand)});
        return true;
    }

    bool expression(int precedence, size_t depth) {
        if (depth > max_depth || !primary(depth))
            return false;
        for (;;) {
            space();
            const Operator* found = nullptr;
            const auto before = pos_;
            for (const auto& op : operators) {
                if (match(op.token, op.word)) {
                    found = &op;
                    break;
                }
            }
            if (!found || found->precedence < precedence) {
                pos_ = before;
                return true;
            }
            if (!expression(found->precedence + 1, depth + 1) || !emit(found->op))
                return false;
        }
    }

    bool primary(size_t depth) {
        if (depth > max_depth)
            return false;
        if (match("not", true) || match("!"))
            return primary(depth + 1) && emit(Op::logical_not);
        if (match("-"))
            return primary(depth + 1) && emit(Op::negate);
        if (match("+"))
            return primary(depth + 1) && emit(Op::positive);
        if (match("("))
            return expression(0, depth + 1) && match(")");
        space();
        if (pos_ == text_.size())
            return false;
        const char c = text_[pos_];
        if (c == '\'' || c == '"') {
            ++pos_;
            std::string literal;
            while (pos_ < text_.size() && text_[pos_] != c) {
                char next = text_[pos_++];
                if (next == '\\' && pos_ < text_.size() && (text_[pos_] == c || text_[pos_] == '\\'))
                    next = text_[pos_++];
                literal += next;
            }
            if (pos_ == text_.size())
                return false;
            ++pos_;
            return emit(Op::literal, Value(std::move(literal)));
        }
        const auto start = pos_;
        if (c == '$')
            ++pos_;
        while (pos_ < text_.size() && token_char(text_[pos_]))
            ++pos_;
        if (start == pos_)
            return false;
        std::string token(text_.substr(start, pos_ - start));
        if (c == '#' || c == '$')
            return token.size() > 1 && emit(c == '#' ? Op::binding : Op::variable, Value(std::move(token)));
        if (token == "null")
            return emit(Op::literal);
        if (auto number = NumberPrefix(token))
            return emit(Op::literal, std::move(*number));
        if (const auto boolean = BooleanWord(token))
            return emit(Op::literal, Value(*boolean));
        return emit(Op::literal, Value(std::move(token)));
    }
};

struct Interpreter {
    enum class Reference { none, from_value, from_text_result };

    struct Operand {
        Value value;
        Reference reference;

        Operand(Value value = {}, Reference reference = Reference::none)
            : value(std::move(value)), reference(reference) {
        }

        bool IsText() const {
            return value.IsString() && reference != Reference::from_text_result;
        }
    };

    static Operand ReadBinding(const std::string& name, const ExprEnv& env) {
        if (!env.binding)
            return Value(name);
        Value value;
        if (!env.binding(name, value))
            return {};
        const auto reference = value.IsString() && !value.IsLiteralString() && value.string.starts_with('#')
                                   ? Reference::from_value
                                   : Reference::none;
        return {std::move(value), reference};
    }

    static Operand ParseTextResult(std::string text) {
        // The text-producing operators run their result through the operand parser again.
        if (text.size() >= 2 && (text.front() == '\'' || text.front() == '"') && text.back() == text.front())
            return Value(text.substr(1, text.size() - 2));
        if (text.starts_with('#'))
            return {Value(std::move(text)), Reference::from_text_result};
        if (auto number = NumberPrefix(text))
            return std::move(*number);
        if (const auto boolean = BooleanWord(text))
            return Value(*boolean);
        return Value(std::move(text));
    }

    static Operand Format(std::string_view format, std::string_view text) {
        if (!format.starts_with("%.") || !format.ends_with('s'))
            return ParseTextResult(std::string(text));

        format.remove_prefix(2);
        const auto start = format.find_first_not_of(" \t\r\n\f\v");
        format.remove_prefix(start);
        if (format.starts_with('+'))
            format.remove_prefix(1);
        std::size_t count = 0;
        const auto parsed = std::from_chars(format.data(), format.data() + format.size(), count);
        if (parsed.ec == std::errc{})
            text = text.substr(0, count);
        return ParseTextResult(std::string(text));
    }

    static bool Equal(const Operand& left, const Operand& right) {
        const auto& a = left.value;
        const auto& b = right.value;
        if (left.IsText() && right.IsText())
            return StringOperand(a) == StringOperand(b);
        if (left.IsText() || right.IsText())
            return !ExpressionTruthy(a) && !ExpressionTruthy(b);
        if (a.IsBool() || b.IsBool())
            return ExpressionTruthy(a) == ExpressionTruthy(b);
        return AsFloat(a) == AsFloat(b);
    }

    static bool Less(const Operand& left, const Operand& right) {
        const auto& a = left.value;
        const auto& b = right.value;
        if (left.IsText() && right.IsText())
            return StringOperand(a) < StringOperand(b);
        if (left.IsText() || right.IsText())
            return !ExpressionTruthy(a) && ExpressionTruthy(b);
        return AsFloat(a) < AsFloat(b);
    }

    static std::string ConcatText(const Value& value) {
        if (const auto integer = value.Integer())
            return std::to_string(*integer);
        return std::string(StringOperand(value));
    }

    static Value Unary(Op op, const Value& value) {
        if (op == Op::logical_not)
            return Value(!ExpressionTruthy(value));
        if (IsFloat(value)) {
            const auto number = AsFloat(value);
            return Value(static_cast<double>(op == Op::negate ? -number : number));
        }
        const auto number = AsInteger(value);
        return Value(op == Op::negate ? SignedBits(0u - static_cast<std::uint32_t>(number)) : number);
    }

    static Operand Arithmetic(Op op, const Operand& first, const Operand& second) {
        const auto& a = first.value;
        const auto& b = second.value;
        if (op == Op::divide && AsFloat(b) == 0)
            return first;
        if (IsFloat(a) || IsFloat(b)) {
            const float x = AsFloat(a), y = AsFloat(b);
            switch (op) {
            case Op::add:
                return Value(static_cast<double>(x + y));
            case Op::subtract:
                return Value(static_cast<double>(x - y));
            case Op::multiply:
                return Value(static_cast<double>(x * y));
            case Op::divide:
                return Value(static_cast<double>(x / y));
            case Op::modulo:
                return Value(y == 0 ? 0.0 : static_cast<double>(std::fmod(x, y)));
            default:
                return {};
            }
        }

        const auto left = AsInteger(a), right = AsInteger(b);
        const auto x = static_cast<std::uint32_t>(left), y = static_cast<std::uint32_t>(right);
        switch (op) {
        case Op::add:
            return Value(SignedBits(x + y));
        case Op::subtract:
            return Value(SignedBits(x - y));
        case Op::multiply:
            return Value(SignedBits(x * y));
        case Op::divide:
            return Value(SignedBits(static_cast<std::uint32_t>(static_cast<std::int64_t>(left) / right)));
        case Op::modulo:
            return Value(right == 0 ? 0 : static_cast<std::int64_t>(left) % right);
        default:
            return {};
        }
    }

    static Operand Binary(Op op, const Operand& left, const Operand& right) {
        const auto& a = left.value;
        const auto& b = right.value;
        switch (op) {
        case Op::add:
            if (left.IsText() || right.IsText())
                return ParseTextResult(ConcatText(a) + ConcatText(b));
            return Arithmetic(op, left, right);
        case Op::subtract:
            if (left.IsText()) {
                const auto text = StringOperand(a);
                const auto cut = StringOperand(b);
                if (cut.empty())
                    return ParseTextResult(std::string(text));
                std::string result;
                size_t begin = 0;
                for (auto at = text.find(cut); at != std::string_view::npos; at = text.find(cut, begin)) {
                    result.append(text.substr(begin, at - begin));
                    begin = at + cut.size();
                }
                result.append(text.substr(begin));
                return ParseTextResult(std::move(result));
            }
            if (right.IsText())
                return left;
            return Arithmetic(op, left, right);
        case Op::multiply:
            if (left.IsText())
                return Format(StringOperand(a), StringOperand(b));
            if (right.IsText())
                return left;
            return Arithmetic(op, left, right);
        case Op::divide:
            if (left.IsText()) {
                const auto text = StringOperand(a);
                const auto needle = StringOperand(b);
                if (needle.empty())
                    return Value(text.empty() ? 1 : 0);
                int count = 0;
                for (size_t at = 0; (at = text.find(needle, at)) != std::string_view::npos;
                     at += needle.size())
                    ++count;
                return Value(count);
            }
            if (right.IsText())
                return a.IsNumber() && !a.Integer() ? Value(0.0) : Value(0);
            return Arithmetic(op, left, right);
        case Op::modulo:
            return Arithmetic(op, left, right);
        case Op::equal:
            return Value(Equal(left, right));
        case Op::not_equal:
            return Value(!Equal(left, right));
        case Op::less:
            return Value(Less(left, right));
        case Op::less_equal:
            return Value(Less(left, right) || Equal(left, right));
        case Op::greater:
            return Value(Less(right, left));
        case Op::greater_equal:
            return Value(Less(right, left) || Equal(left, right));
        case Op::logical_and:
            return Value(ExpressionTruthy(a) && ExpressionTruthy(b));
        case Op::logical_or:
            return Value(ExpressionTruthy(a) || ExpressionTruthy(b));
        default:
            return {};
        }
    }

    static bool Normalize(Value& value, size_t& copied) {
        if (value.IsNumber()) {
            value = IsFloat(value) ? Value(static_cast<double>(AsFloat(value))) : Value(AsInteger(value));
            return std::isfinite(value.number);
        }
        return !value.IsString() ||
               (value.string.size() <= max_source && (copied += value.string.size()) <= max_strings);
    }

    static bool Run(const Program& program, const ExprEnv& env, Value& out) {
        std::vector<Operand> stack;
        stack.reserve(16);
        size_t copied = 0;
        for (const auto& instruction : program) {
            Operand next;
            switch (instruction.op) {
            case Op::literal:
                next = instruction.operand;
                break;
            case Op::binding:
                next = ReadBinding(instruction.operand.string, env);
                break;
            case Op::variable:
                if (!env.variable || !env.variable(instruction.operand.string, next.value))
                    next.value = {};
                else if (next.value.IsString() && !next.value.IsLiteralString() &&
                         next.value.string.starts_with('#'))
                    next = ReadBinding(next.value.string, env);
                break;
            case Op::positive:
            case Op::negate:
            case Op::logical_not:
                if (stack.empty())
                    return false;
                next = Unary(instruction.op, stack.back().value);
                stack.pop_back();
                break;
            default:
                if (stack.size() < 2)
                    return false;
                next = Binary(instruction.op, stack[stack.size() - 2], stack.back());
                stack.pop_back();
                stack.pop_back();
                break;
            }
            if (!Normalize(next.value, copied))
                return false;
            stack.push_back(std::move(next));
        }
        if (stack.size() != 1)
            return false;
        auto& result = stack.back();
        if (result.reference != Reference::none) {
            // Only a reference that survives reduction as the final operand is looked up here.
            result = ReadBinding(result.value.string, env);
            if (!Normalize(result.value, copied))
                return false;
        }
        out = std::move(result.value);
        return true;
    }
};
}

std::string ExpressionNumberLiteral(const json::Value& value) {
    if (!IsFloat(value)) {
        const auto integer = AsInteger(value);
        // The magnitude of INT32_MIN would be parsed as a float before unary minus.
        if (integer == std::numeric_limits<std::int32_t>::min())
            return "(-2147483647 - 1)";
        return std::to_string(integer);
    }

    const auto number = AsFloat(value);
    if (!std::isfinite(number))
        return "null";
    if (std::fpclassify(number) == FP_SUBNORMAL) {
        // Keep the parsed literal normal, then scale it back with an exact factor of 2^-24.
        const auto scaled = Value(static_cast<double>(std::ldexp(number, 24)));
        return "(" + ExpressionNumberLiteral(scaled) + " * .000000059604644775390625)";
    }
    // A leading dot bypasses the client's integer-prefix parser for substituted float operands.
    char buffer[48];
    const auto result =
        std::to_chars(buffer, buffer + sizeof(buffer), std::abs(number), std::chars_format::scientific);
    if (result.ec != std::errc{})
        return "null";
    const std::string_view repr(buffer, static_cast<size_t>(result.ptr - buffer));
    const auto separator = repr.find('e');
    auto tail = repr.substr(separator + 1);
    if (tail.starts_with('+'))
        tail.remove_prefix(1);
    int exponent = 0;
    std::from_chars(tail.data(), tail.data() + tail.size(), exponent);
    const int scale = exponent + 1;

    std::string literal = std::signbit(number) ? "-." : ".";
    // A minus in an authored exponent starts a subtraction. Write small magnitudes in fixed notation.
    if (scale < 0)
        literal.append(static_cast<size_t>(-scale), '0');
    literal += repr.front();
    if (separator > 1)
        literal += repr.substr(2, separator - 2);
    if (scale > 0) {
        literal += 'e';
        literal += std::to_string(scale);
    }
    return literal;
}

bool IsExpression(std::string_view text) {
    size_t a = 0, b = text.size();
    while (a < b && std::isspace(static_cast<unsigned char>(text[a])))
        a++;
    while (b > a && std::isspace(static_cast<unsigned char>(text[b - 1])))
        b--;
    return b - a >= 2 && text[a] == '(' && text[b - 1] == ')';
}

bool UsesBindings(std::string_view text) {
    char quote = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quote) {
            if (c == quote)
                quote = 0;
            else if (c == '\\' && i + 1 < text.size() && (text[i + 1] == quote || text[i + 1] == '\\'))
                ++i;
            continue;
        }
        if (c == '\'' || c == '"') {
            quote = c;
            continue;
        }
        if (c == '#')
            return true;
    }
    return false;
}

bool Truthy(const json::Value& v) {
    switch (v.type) {
    case json::Value::Type::Bool:
        return v.boolean;
    case json::Value::Type::Number:
        return v.number != 0.0;

    case json::Value::Type::String:
        return !v.string.empty() && v.string != "false" && v.string != "0" && v.string[0] != '$';
    case json::Value::Type::Array:
        return !v.array.empty();
    case json::Value::Type::Object:
        return !v.object.empty();
    default:
        return false;
    }
}

bool EvalExpression(std::string_view text, const ExprEnv& env, json::Value& out) {
    out = {};
    if (text.size() > max_source)
        return false;

    thread_local std::unordered_map<std::string, std::shared_ptr<const Program>> cache;
    std::shared_ptr<const Program> program;
    if (text.size() <= 1024) {
        const auto key = std::string(text);
        if (auto it = cache.find(key); it != cache.end())
            program = it->second;
        else {
            program = Compiler(text).compile();
            if (cache.size() >= 4096)
                cache.clear();
            cache.emplace(key, program);
        }
    } else
        program = Compiler(text).compile();
    return program && Interpreter::Run(*program, env, out);
}

std::vector<std::string> ChatVisibilityRules(const std::vector<json::Value>& bindings) {
    std::unordered_map<std::string, std::string> locals;
    std::vector<std::string> rules;
    for (const auto& b : bindings) {
        const auto* target = b.Find("target_property_name");
        const auto* expr = b.Find("source_property_name");
        if (!target || !target->IsString() || !expr || !expr->IsString() || b.Find("source_control_name"))
            continue;
        std::string expanded;
        char quote = 0;
        for (size_t i = 0; i < expr->string.size();) {
            const char c = expr->string[i];
            if (quote) {
                expanded += c;
                if (c == quote)
                    quote = 0;
                ++i;
                continue;
            }
            if (c == '\'' || c == '"') {
                quote = c;
                expanded += c;
                ++i;
                continue;
            }
            if (c == '#') {
                size_t end = i + 1;
                while (
                    end < expr->string.size() &&
                    (std::isalnum(static_cast<unsigned char>(expr->string[end])) || expr->string[end] == '_'))
                    ++end;
                const std::string key = expr->string.substr(i, end - i);
                const auto it = locals.find(key);
                expanded += it == locals.end() ? key : "(" + it->second + ")";
                i = end;
                continue;
            }
            expanded += c;
            ++i;
        }
        if (expanded.size() > 8192)
            continue;
        if (target->string == "#visible") {
            if (expanded.contains("#text") || expanded.contains("#chat_text"))
                rules.push_back(std::move(expanded));
        } else
            locals.insert_or_assign(target->string, std::move(expanded));
    }
    return rules;
}

bool ChatMessageVisible(const std::vector<std::string>& expressions, const std::string& message) {
    for (const auto& expression : expressions) {
        bool unknown = false;
        ExprEnv env;
        env.binding = [&](const std::string& name, json::Value& out) {
            if (name == "#text" || name == "#chat_text") {
                out = json::Value(message);
                return true;
            }
            if (name == "#chat_visible" || name == "#visible") {
                out = json::Value(true);
                return true;
            }
            unknown = true;
            return false;
        };
        json::Value out;
        if (EvalExpression(expression, env, out) && !unknown && !Truthy(out))
            return false;
    }
    return true;
}

}
