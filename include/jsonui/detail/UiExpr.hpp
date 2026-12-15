#pragma once
#include "jsonui/value.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace jsonui::engine {
struct ExprEnv {
    std::function<bool(const std::string& name, json::Value& out)> binding;
    std::function<bool(const std::string& name, json::Value& out)> variable;
};

bool IsExpression(std::string_view text);
std::string ExpressionNumberLiteral(const json::Value& value);
bool CompileExpression(std::string_view text);
bool EvalExpression(std::string_view text, const ExprEnv& env, json::Value& out);
bool Truthy(const json::Value& value);
bool UsesBindings(std::string_view text);
std::vector<std::string> ChatVisibilityRules(const std::vector<json::Value>& bindings);
bool ChatMessageVisible(const std::vector<std::string>& expressions, const std::string& message);
}
