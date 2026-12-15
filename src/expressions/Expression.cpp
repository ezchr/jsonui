#include "jsonui/detail/UiExpr.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <unordered_map>

// JSON UI expression language, matching the game's ExprToken grammar:
//   operators  : or and | = < > <= >= | + - | * / | unary not + -
//   operands   : 'text' "text", integer and real literals (numeric prefix: 5px -> 5),
//                true/false, #binding, $variable, bare words (literal text)
// `or` and `and` share the lowest precedence and associate left, as do the other binary levels.
// Arithmetic on integers stays integral (overflow promotes to real); text participates through
// concatenation (+), removal (-), precision formatting (*) and occurrence counting (/).
namespace jsonui::engine {
namespace {
using Value = json::Value;
constexpr size_t max_source = 65536;
constexpr size_t max_tokens = 1024;
constexpr size_t max_depth = 64;
constexpr size_t max_value_bytes = 65536;
constexpr size_t max_total_bytes = 1024 * 1024;

enum class Op : uint8_t {
    constant,
    binding,
    variable,
    group,
    logical_or,
    logical_and,
    equal,
    less,
    greater,
    less_equal,
    greater_equal,
    add,
    subtract,
    multiply,
    divide,
    positive,
    negative,
    logical_not
};

struct Instruction {
    Op op;
    Value operand;
};

struct Program {
    std::vector<Instruction> code;
    size_t stack = 0;
};

int precedence(Op op) {
    switch (op) {
    case Op::group:
        return 0;
    case Op::logical_or:
    case Op::logical_and:
        return 1;
    case Op::equal:
    case Op::less:
    case Op::greater:
    case Op::less_equal:
    case Op::greater_equal:
        return 2;
    case Op::add:
    case Op::subtract:
        return 3;
    case Op::multiply:
    case Op::divide:
        return 4;
    default:
        return 5;
    }
}

bool unary(Op op) {
    return op == Op::positive || op == Op::negative || op == Op::logical_not;
}

std::optional<Op> operator_token(std::string_view token) {
    if (token == "or")
        return Op::logical_or;
    if (token == "and")
        return Op::logical_and;
    if (token == "not")
        return Op::logical_not;
    if (token == "=")
        return Op::equal;
    if (token == "<")
        return Op::less;
    if (token == ">")
        return Op::greater;
    if (token == "<=")
        return Op::less_equal;
    if (token == ">=")
        return Op::greater_equal;
    if (token == "+")
        return Op::add;
    if (token == "-")
        return Op::subtract;
    if (token == "*")
        return Op::multiply;
    if (token == "/")
        return Op::divide;
    return std::nullopt;
}

// Longest decimal prefix in from_chars "general" syntax: -?digits[.digits][(e|E)[+-]digits].
// (Portable replacement for floating-point std::from_chars, which some standard libraries lack.)
struct real_prefix {
    std::size_t length = 0;
    double value = 0;
    bool out_of_range = false;
};

real_prefix parse_real(std::string_view s) {
    std::size_t i = 0;
    if (i < s.size() && s[i] == '-')
        ++i;
    const std::size_t digits_start = i;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])))
        ++i;
    std::size_t mantissa = i - digits_start;
    if (i < s.size() && s[i] == '.') {
        std::size_t j = i + 1;
        while (j < s.size() && std::isdigit(static_cast<unsigned char>(s[j])))
            ++j;
        mantissa += j - i - 1;
        if (mantissa > 0)
            i = j;
    }
    if (mantissa == 0)
        return {};
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        std::size_t j = i + 1;
        if (j < s.size() && (s[j] == '+' || s[j] == '-'))
            ++j;
        const std::size_t exp_start = j;
        while (j < s.size() && std::isdigit(static_cast<unsigned char>(s[j])))
            ++j;
        if (j > exp_start)
            i = j;
    }
    const std::string copy(s.substr(0, i));
    real_prefix out;
    out.length = i;
    out.value = std::strtod(copy.c_str(), nullptr);
    out.out_of_range = !std::isfinite(out.value);
    return out;
}

bool next_token(std::string_view& input, bool operand, std::string_view& token) {
    constexpr std::string_view separators{"()+-*/<>=!%'\" \t\r\n\v\f"};
    const char first = input.front();
    size_t length = 1;
    if (first == '\'' || first == '"') {
        const auto end = input.find(first, 1);
        if (end == std::string_view::npos)
            return false;
        length = end + 1;
    } else if ((first == '<' || first == '>') && input.size() > 1 && input[1] == '=') {
        length = 2;
    } else if (separators.find(first) == std::string_view::npos ||
               (operand && first == '-' && input.size() > 1 &&
                (std::isdigit(static_cast<unsigned char>(input[1])) || input[1] == '.'))) {
        if (std::isdigit(static_cast<unsigned char>(first)) || first == '.' || first == '-') {
            const auto prefix = parse_real(input);
            if (prefix.length)
                length = std::max(length, prefix.length);
        }
        const auto separator = input.find_first_of(separators, length);
        length = separator == std::string_view::npos ? input.size() : separator;
    }
    token = input.substr(0, length);
    input.remove_prefix(length);
    return true;
}

std::optional<Value> literal(std::string_view token) {
    if (token.front() == '\'' || token.front() == '"')
        return Value(std::string(token.substr(1, token.size() - 2)));
    const char* end = token.data() + token.size();
    std::int64_t integer{};
    const auto integral = std::from_chars(token.data(), end, integer);
    if (integral.ec == std::errc{} &&
        (integral.ptr == end || (*integral.ptr != '.' && *integral.ptr != 'e' && *integral.ptr != 'E')))
        return Value::Integer(integer);
    const auto decimal = parse_real(token);
    if (decimal.length) {
        if (decimal.out_of_range)
            return std::nullopt;
        if (decimal.length == token.size() || integral.ec == std::errc::result_out_of_range ||
            integral.ec != std::errc{})
            return Value(decimal.value);
    }
    if (integral.ec == std::errc{})
        return Value::Integer(integer);
    if (token == "true" || token == "false")
        return Value(token == "true");
    return Value(std::string(token));
}

std::shared_ptr<const Program> compile(std::string_view source) {
    if (source.size() > max_source)
        return {};
    auto program = std::make_shared<Program>();
    std::vector<Op> operators;
    size_t depth = 0, tokens = 0, stack = 0, constant_bytes = 0;
    bool operand = true, after_unary = false;
    const auto emit = [&] {
        const auto op = operators.back();
        operators.pop_back();
        program->code.push_back({op, {}});
        if (!unary(op))
            --stack;
    };
    for (;;) {
        const auto start = source.find_first_not_of(" \t\r\n\v\f");
        if (start == std::string_view::npos)
            break;
        source.remove_prefix(start);
        if (++tokens > max_tokens)
            return {};
        std::string_view token;
        if (!next_token(source, operand && !after_unary, token))
            return {};
        if (token == "(") {
            if (!operand || ++depth > max_depth)
                return {};
            operators.push_back(Op::group);
            after_unary = false;
        } else if (token == ")") {
            if (operand || depth == 0)
                return {};
            while (operators.back() != Op::group)
                emit();
            operators.pop_back();
            --depth;
        } else if (auto op = operator_token(token)) {
            if (operand) {
                if (after_unary || (*op != Op::logical_not && *op != Op::add && *op != Op::subtract))
                    return {};
                if (*op == Op::add)
                    *op = Op::positive;
                if (*op == Op::subtract)
                    *op = Op::negative;
                after_unary = true;
            } else {
                if (*op == Op::logical_not)
                    return {};
                while (!operators.empty() && precedence(operators.back()) >= precedence(*op))
                    emit();
                operand = true;
                after_unary = false;
            }
            operators.push_back(*op);
        } else {
            if (!operand || token == "!" || token == "%" || token == "=")
                return {};
            if ((token.front() == '#' || token.front() == '$') && token.size() == 1)
                return {};
            Value value;
            Op kind = Op::constant;
            if (token.front() == '#') {
                kind = Op::binding;
                value = Value(std::string(token));
            } else if (token.front() == '$') {
                kind = Op::variable;
                value = Value(std::string(token));
            } else {
                auto parsed = literal(token);
                if (!parsed)
                    return {};
                value = std::move(*parsed);
                if (value.IsString()) {
                    constant_bytes += value.StringOrEmpty().size();
                    if (value.StringOrEmpty().size() > max_value_bytes || constant_bytes > max_total_bytes)
                        return {};
                }
            }
            program->code.push_back({kind, std::move(value)});
            program->stack = std::max(program->stack, ++stack);
            operand = false;
            after_unary = false;
        }
    }
    if (operand || depth)
        return {};
    while (!operators.empty())
        emit();
    return program;
}

bool truth(const Value& value) {
    switch (value.GetType()) {
    case Value::Type::Bool:
        return value.BoolOr();
    case Value::Type::Number:
        return value.NumberOr() != 0;
    case Value::Type::String:
        return !value.StringOrEmpty().empty();
    case Value::Type::Array:
        return !value.ArrayOrEmpty().empty();
    case Value::Type::Object:
        return !value.ObjectOrEmpty().empty();
    default:
        return false;
    }
}

bool integral(const Value& v) {
    return v.IsInteger() || v.IsBool() || v.IsNull();
}

std::int64_t integer_of(const Value& v) {
    if (v.IsInteger())
        return v.IntegerOr();
    return v.BoolOr() ? 1 : 0;
}

double numeric(const Value& value) {
    if (value.IsNumber())
        return value.NumberOr();
    if (value.IsBool())
        return value.BoolOr() ? 1 : 0;
    if (value.IsString()) {
        std::string_view run = value.StringOrEmpty();
        const auto start = run.find_first_not_of(" \t\r\n\v\f");
        if (start == std::string_view::npos)
            return 0;
        run.remove_prefix(start);
        if (run.starts_with('+'))
            run.remove_prefix(1);
        const auto parsed = parse_real(run);
        return parsed.length && !parsed.out_of_range ? parsed.value : 0;
    }
    return 0;
}

std::string as_text(const Value& value) {
    if (value.IsString())
        return value.StringOrEmpty();
    if (value.IsBool())
        return value.BoolOr() ? "true" : "false";
    return {};
}

std::string concat_text(const Value& value) {
    if (value.IsInteger())
        return std::to_string(value.IntegerOr());
    return as_text(value);
}

std::optional<Value> finite(double number) {
    if (!std::isfinite(number))
        return std::nullopt;
    return Value(number);
}

Value occurrences(const std::string& text, const std::string& needle, bool remove) {
    if (!remove && text.empty() && needle.empty())
        return Value::Integer(1);
    if (needle.empty() || needle.size() > text.size())
        return remove ? Value(text) : Value::Integer(0);
    std::vector<size_t> prefix(needle.size());
    for (size_t i = 1, matched = 0; i < needle.size(); ++i) {
        while (matched && needle[i] != needle[matched])
            matched = prefix[matched - 1];
        if (needle[i] == needle[matched])
            ++matched;
        prefix[i] = matched;
    }
    std::int64_t count = 0;
    std::string rest;
    size_t copied = 0;
    for (size_t i = 0, matched = 0; i < text.size(); ++i) {
        while (matched && text[i] != needle[matched])
            matched = prefix[matched - 1];
        if (text[i] == needle[matched])
            ++matched;
        if (matched == needle.size()) {
            if (remove)
                rest.append(text, copied, i + 1 - matched - copied);
            copied = i + 1;
            matched = 0;
            ++count;
        }
    }
    if (!remove)
        return Value::Integer(count);
    rest.append(text, copied);
    return Value(std::move(rest));
}

Value format_operand(const std::string& spec, const Value& value) {
    auto text = as_text(value);
    if (!spec.starts_with("%.") || !spec.ends_with('s'))
        return Value(std::move(text));
    std::string_view digits = std::string_view(spec).substr(2);
    const auto skip = digits.find_first_not_of(" \t\r\n\f\v");
    digits.remove_prefix(skip == std::string_view::npos ? digits.size() : skip);
    if (digits.starts_with('+'))
        digits.remove_prefix(1);
    std::uint64_t precision{};
    const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), precision);
    if (parsed.ec == std::errc{} && parsed.ptr != digits.data() && precision < text.size())
        text.resize(static_cast<size_t>(precision));
    return Value(std::move(text));
}

std::optional<Value> arithmetic(Op op, const Value& left, const Value& right) {
    const bool integer = integral(left) && integral(right);
    const double x = numeric(left), y = numeric(right);
    if (op == Op::divide && y == 0)
        return left;
    if (integer) {
        constexpr auto Min = std::numeric_limits<std::int64_t>::min();
        constexpr auto Max = std::numeric_limits<std::int64_t>::max();
        const auto a = integer_of(left), b = integer_of(right);
        switch (op) {
        case Op::add:
            if (!((b > 0 && a > Max - b) || (b < 0 && a < Min - b)))
                return Value::Integer(a + b);
            break;
        case Op::subtract:
            if (!((b < 0 && a > Max + b) || (b > 0 && a < Min + b)))
                return Value::Integer(a - b);
            break;
        case Op::multiply:
            if (b == 0)
                return Value::Integer(0);
            if (b > 0 && a <= Max / b && a >= Min / b)
                return Value::Integer(a * b);
            if (b == -1 && a != Min)
                return Value::Integer(-a);
            if (b < -1 && a >= Max / b && a <= Min / b)
                return Value::Integer(a * b);
            break;
        case Op::divide:
            if (!(a == Min && b == -1))
                return Value::Integer(a / b);
            break;
        default:
            return std::nullopt;
        }
    }
    switch (op) {
    case Op::add:
        return finite(x + y);
    case Op::subtract:
        return finite(x - y);
    case Op::multiply:
        return finite(x * y);
    case Op::divide:
        return finite(x / y);
    default:
        return std::nullopt;
    }
}

std::optional<Value> binary(Op op, const Value& left, const Value& right) {
    const auto* a = left.IsString() ? &left.StringOrEmpty() : nullptr;
    const auto* b = right.IsString() ? &right.StringOrEmpty() : nullptr;
    switch (op) {
    case Op::logical_or:
        return Value(truth(left) || truth(right));
    case Op::logical_and:
        return Value(truth(left) && truth(right));
    case Op::equal:
        if (a && b)
            return Value(*a == *b);
        if (left.IsBool() || right.IsBool())
            return Value(truth(left) == truth(right));
        if (left.IsNull() || right.IsNull())
            return Value(left.IsNull() && right.IsNull());
        return Value(numeric(left) == numeric(right));
    case Op::less:
        return Value(a && b ? *a < *b : numeric(left) < numeric(right));
    case Op::greater:
        return Value(a && b ? *a > *b : numeric(left) > numeric(right));
    case Op::less_equal:
        return Value(a && b ? *a <= *b : numeric(left) <= numeric(right));
    case Op::greater_equal:
        return Value(a && b ? *a >= *b : numeric(left) >= numeric(right));
    case Op::add:
        if (a || b) {
            auto first = concat_text(left);
            const auto second = concat_text(right);
            if (first.size() + second.size() > max_value_bytes)
                return std::nullopt;
            first += second;
            return Value(std::move(first));
        }
        break;
    case Op::multiply:
        if (a)
            return format_operand(*a, right);
        if (b)
            return left;
        break;
    case Op::subtract:
        if (a && b)
            return occurrences(*a, *b, true);
        if (a)
            return left;
        break;
    case Op::divide:
        if (a)
            return occurrences(*a, as_text(right), false);
        if (b)
            return left.IsReal() ? Value(0.0) : Value::Integer(0);
        break;
    default:
        return std::nullopt;
    }
    return arithmetic(op, left, right);
}

std::optional<Value> apply_unary(Op op, const Value& value) {
    if (op == Op::logical_not)
        return Value(!truth(value));
    if (value.IsInteger() || value.IsBool()) {
        const auto integer = integer_of(value);
        if (op == Op::positive)
            return Value::Integer(integer);
        if (integer != std::numeric_limits<std::int64_t>::min())
            return Value::Integer(-integer);
    }
    return finite(op == Op::positive ? numeric(value) : -numeric(value));
}

bool run(const Program& program, const ExprEnv& env, Value& out) {
    std::vector<Value> stack;
    stack.reserve(program.stack + 1);
    size_t bytes = 0;
    const auto account = [&](const Value& v) {
        if (v.IsNumber() && !std::isfinite(v.NumberOr()))
            return false;
        if (!v.IsString())
            return true;
        if (v.StringOrEmpty().size() > max_value_bytes)
            return false;
        bytes += v.StringOrEmpty().size();
        return bytes <= max_total_bytes;
    };
    for (const auto& instruction : program.code) {
        switch (instruction.op) {
        case Op::constant:
            stack.push_back(instruction.operand);
            break;
        case Op::binding:
        case Op::variable: {
            Value value;
            const auto& lookup = instruction.op == Op::binding ? env.binding : env.variable;
            if (!lookup || !lookup(instruction.operand.StringOrEmpty(), value))
                return false;
            if (value.IsArray() || value.IsObject())
                return false;
            stack.push_back(std::move(value));
            break;
        }
        default: {
            if (stack.empty())
                return false;
            auto right = std::move(stack.back());
            stack.pop_back();
            std::optional<Value> result;
            if (unary(instruction.op))
                result = apply_unary(instruction.op, right);
            else {
                if (stack.empty())
                    return false;
                result = binary(instruction.op, stack.back(), right);
                stack.pop_back();
            }
            if (!result)
                return false;
            stack.push_back(std::move(*result));
            break;
        }
        }
        if (!account(stack.back()))
            return false;
    }
    if (stack.size() != 1)
        return false;
    out = std::move(stack.back());
    return true;
}

std::shared_ptr<const Program> cached(std::string_view text) {
    struct Hash {
        using is_transparent = void;
        size_t operator()(std::string_view key) const noexcept { return std::hash<std::string_view>{}(key); }
    };
    thread_local std::unordered_map<std::string, std::shared_ptr<const Program>, Hash, std::equal_to<>> cache;
    if (text.size() > 1024)
        return compile(text);
    if (auto it = cache.find(text); it != cache.end())
        return it->second;
    auto program = compile(text);
    if (cache.size() >= 4096)
        cache.clear();
    cache.emplace(std::string(text), program);
    return program;
}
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
    for (const char c : text) {
        if (quote) {
            if (c == quote)
                quote = 0;
            continue;
        }
        if (c == '\'' || c == '"') {
            quote = c;
            continue;
        }
        if (c == '#' || c == '$')
            return true;
    }
    return false;
}

bool Truthy(const json::Value& v) {
    return truth(v);
}

bool CompileExpression(std::string_view text) {
    return cached(text) != nullptr;
}

bool EvalExpression(std::string_view text, const ExprEnv& env, json::Value& out) {
    out = {};
    if (text.size() > max_source)
        return false;
    const auto program = cached(text);
    return program && run(*program, env, out);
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
        const auto& source = expr->StringOrEmpty();
        for (size_t i = 0; i < source.size();) {
            const char c = source[i];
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
                while (end < source.size() &&
                       (std::isalnum(static_cast<unsigned char>(source[end])) || source[end] == '_'))
                    ++end;
                const std::string key = source.substr(i, end - i);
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
        if (target->StringOrEmpty() == "#visible") {
            if (expanded.contains("#text") || expanded.contains("#chat_text"))
                rules.push_back(std::move(expanded));
        } else
            locals.insert_or_assign(target->StringOrEmpty(), std::move(expanded));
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
