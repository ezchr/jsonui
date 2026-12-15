#include <cmath>
#include <iostream>
#include <jsonui/detail/UiExpr.hpp>
#include <limits>
using namespace jsonui;
using namespace jsonui::engine;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            std::cerr << __LINE__ << ": " #x "\n";                                                           \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (false)

int main() {
    json::Value result;
    ExprEnv env;
    int binding = 7;
    env.binding = [&](const std::string& name, json::Value& out) {
        if (name != "#x")
            return false;
        out = json::Value(binding);
        return true;
    };
    CHECK(EvalExpression("(#x * 3 + 2)", env, result) && result.number == 23);
    binding = 10;
    CHECK(EvalExpression("(#x * 3 + 2)", env, result) && result.number == 32);
    CHECK(EvalExpression("(2 + 3 * 4 = 14 and not false)", env, result) && result.boolean);
    CHECK(EvalExpression("(true or false and false)", env, result) && result.IsBool() && !result.boolean);
    CHECK(EvalExpression("(true or (false and false))", env, result) && result.boolean);
    CHECK(EvalExpression("(not 2 = 1)", env, result) && !result.boolean);
    CHECK(EvalExpression("(+true)", env, result) && result.Integer() == 1);
    CHECK(EvalExpression("(+ '42')", env, result) && result.Integer() == 0);
    CHECK(EvalExpression("(+-2 * 3)", env, result) && result.Integer() == -6);
    CHECK(EvalExpression("(-2147483648)", env, result) && !result.Integer() &&
          result.number == -2147483648.0);
    CHECK(EvalExpression("(-2147483647)", env, result) && result.Integer() == -2147483647);
    CHECK(EvalExpression("('banana' / 'an')", env, result) && result.number == 2);
    CHECK(EvalExpression("('aaaaa' - 'aa')", env, result) && result.string == "a");
    CHECK(EvalExpression("(9 / 0)", env, result) && result.number == 9);
    CHECK(EvalExpression("(2 * 'foo')", env, result) && result.number == 2);
    CHECK(EvalExpression("('%.3s' * 'abcdef')", env, result) && result.string == "abc");
    CHECK(EvalExpression("('unused' * 'sample')", env, result) && result.string == "sample");
    CHECK(EvalExpression("('%. +2tail s' * 'sample')", env, result) && result.string == "sa");
    CHECK(EvalExpression("('%.-2s' * 'sample')", env, result) && result.string == "sample");
    CHECK(EvalExpression("('%.18446744073709551616s' * 'sample')", env, result) && result.string == "sample");
    CHECK(EvalExpression("('%.2s' * false)", env, result) && result.string == "fa");
    CHECK(EvalExpression("('%.2s' * 1234)", env, result) && result.IsString() && result.string.empty());
    CHECK(EvalExpression("('%.1s' * '\xc3\xa9')", env, result) && result.string == "\xc3");
    const std::string embedded("a\0b", 3);
    env.variable = [&](const std::string&, json::Value& out) {
        out = json::Value(embedded);
        return true;
    };
    CHECK(EvalExpression("('%.3s' * $value)", env, result) && result.string == "a");
    CHECK(EvalExpression("($value = 'a')", env, result) && result.boolean);
    CHECK(EvalExpression("($value < 'aa')", env, result) && result.boolean);
    CHECK(EvalExpression("($value + 'c')", env, result) && result.string == "ac");
    CHECK(EvalExpression("($value / 'b')", env, result) && result.Integer() == 0);
    CHECK(EvalExpression("('batch22' - 2)", env, result) && result.string == "batch22");
    CHECK(EvalExpression("(5 - 'batch')", env, result) && result.Integer() == 5);
    CHECK(EvalExpression("(('v' + 9) - 'v')", env, result) && result.Integer() == 9);
    CHECK(EvalExpression("('%.2s' * '42 notes')", env, result) && result.Integer() == 42);
    CHECK(EvalExpression("('ye' + 's')", env, result) && result.IsBool() && result.boolean);
    CHECK(EvalExpression("(YES and not No)", env, result) && result.boolean);
    CHECK(EvalExpression("('no')", env, result) && result.IsString() && result.string == "no");
    CHECK(EvalExpression("(('1' + '2') * 2)", env, result) && result.Integer() == 24);
    CHECK(EvalExpression("(1e2 + .5)", env, result) && result.number == 1.5);
    CHECK(EvalExpression("(1e-2)", env, result) && result.Integer() == -1);
    CHECK(EvalExpression("(.5e+1)", env, result) && !result.Integer() && result.number == 1.5);
    CHECK(EvalExpression("(12pieces + 3)", env, result) && result.Integer() == 15);
    CHECK(EvalExpression("(report:ready)", env, result) && result.string == "report:ready");
    CHECK(EvalExpression("(.1e40)", env, result) && result.IsString() && result.string == ".1e40");
    const float samples[] = {0.0f,
                             -0.0f,
                             .0023f,
                             -.000023f,
                             std::numeric_limits<float>::min(),
                             std::numeric_limits<float>::denorm_min(),
                             -std::numeric_limits<float>::denorm_min(),
                             std::numeric_limits<float>::max()};
    for (float sample : samples) {
        const auto token = ExpressionNumberLiteral(json::Value(static_cast<double>(sample)));
        CHECK(EvalExpression("(" + token + ")", env, result) && result.IsNumber() && !result.Integer() &&
              result.number == sample && std::signbit(result.number) == std::signbit(sample));
    }
    CHECK(EvalExpression("('value ' + (5 + 2))", env, result) && result.string == "value 7");
    CHECK(EvalExpression("('value ' + 7.0)", env, result) && result.string == "value 7");
    CHECK(EvalExpression("(7e0 + ' values')", env, result) && result.Integer() == 7);
    CHECK(EvalExpression("('value ' + (.25 * 2))", env, result) && result.string == "value ");
    CHECK(EvalExpression("('value ' + (2147483647 + 1))", env, result) &&
          result.string == "value -2147483648");
    CHECK(EvalExpression("('value ' + 2147483648)", env, result) && result.string == "value ");
    CHECK(EvalExpression("(2147483647 * 2)", env, result) && result.Integer() == -2);
    CHECK(EvalExpression("(16777217 = 16777216)", env, result) && result.boolean);
    CHECK(EvalExpression("(16777217 > 16777216)", env, result) && !result.boolean);
    CHECK(EvalExpression("(('a' < 'b') and (true = -3))", env, result) && result.boolean);
    CHECK(EvalExpression("('not a number' = 0)", env, result) && !result.boolean);
    CHECK(EvalExpression("(.16777216e8 + 1)", env, result) && !result.Integer() && result.number == 16777216);
    CHECK(EvalExpression("(7 / 3)", env, result) && result.Integer() == 2);
    CHECK(EvalExpression("(7.0 / 2)", env, result) && result.Integer() == 3);
    CHECK(EvalExpression("(.7e1 / 2)", env, result) && !result.Integer() && result.number == 3.5);
    CHECK(EvalExpression("((2147483647 + 1) % -1)", env, result) && result.Integer() == 0);
    env.variable = [](const std::string&, json::Value& out) {
        out = json::Value(UINT64_MAX);
        return true;
    };
    CHECK(EvalExpression("($value + 1)", env, result) && result.Integer() == 0);
    CHECK(EvalExpression("('a\\'b' + 'c')", env, result) && result.string == "a'bc");
    CHECK(!EvalExpression(std::string(100, '(') + "1" + std::string(100, ')'), env, result));
    CHECK(!EvalExpression("(.1e39 * .1e39)", env, result));
    CHECK(!EvalExpression("(3 + )", env, result));
    for (int i = 0; i < 5000; ++i)
        CHECK(EvalExpression("(" + std::to_string(i) + "+#x)", env, result) && result.number == i + binding);

    CHECK(EvalExpression("('#' + 'x')", env, result) && result.Integer() == binding);
    CHECK(EvalExpression("('#' + 'x' + '-suffix')", {}, result) && result.string == "#x-suffix");
    CHECK(EvalExpression("(('#' + 'x') + 1)", env, result) && result.Integer() == 1);
    CHECK(EvalExpression("('#x')", env, result) && result.IsString() && result.string == "#x");
    CHECK(EvalExpression("('#' + 'missing')", env, result) && result.IsNull());
    CHECK(EvalExpression("('%.2s' * '#x-extra')", env, result) && result.Integer() == binding);
    CHECK(EvalExpression("('#x-extra' - '-extra')", env, result) && result.Integer() == binding);
    env.variable = [](const std::string&, json::Value& out) {
        out = json::Value("#x");
        return true;
    };
    CHECK(EvalExpression("($reference + 1)", env, result) && result.Integer() == binding + 1);
    std::cout << "Expression checks passed\n";
}
