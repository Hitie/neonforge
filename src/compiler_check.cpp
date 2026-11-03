#include "compiler_internal.hpp"
#include "data_internal.hpp"
#include "manifest.hpp"
#include "resource_model.hpp"
#include <algorithm>
#include <charconv>
#include <functional>

namespace nf::compiler::detail
{
namespace
{
struct Typed
{
    std::string type;
    Json node;
};
struct Symbols
{
    std::map<std::string, const Function *, std::less<>> functions;
    std::map<std::string, Json, std::less<>> constants;
    std::map<std::string, std::string, std::less<>> imports;
};
struct Checker
{
    const Module &module;
    const std::map<std::string, Symbols, std::less<>> &symbols;
    Json::Object &source_map;
    size_t &nodes;
    std::string function_name;
    size_t local_id = 0, bindings = 0;
    using Scope = std::map<std::string, std::string, std::less<>>;
    Json node(Json::Object result, Span where)
    {
        if (++nodes > 65536)
            module.source.fail("limit", "emitted node limit", where);
        auto id = module.name + "." + function_name + "#" + std::to_string(local_id++);
        source_map.emplace(id, module.source.span(where));
        result.emplace("id", str(id));
        return Json(std::move(result));
    }
    [[noreturn]] void error(std::string code, std::string message, Span where) const
    {
        module.source.fail(std::move(code), std::move(message), where);
    }
    void same(std::string_view actual, std::string_view expected, Span where) const
    {
        if (actual != expected)
            error("type", "expected " + std::string(expected) + ", got " + std::string(actual),
                  where);
    }
    std::pair<std::string, std::string> target(std::string name, Span where) const
    {
        auto dot = name.find('.');
        if (dot == name.npos)
            return {module.name, std::move(name)};
        auto alias = name.substr(0, dot);
        auto found = symbols.at(module.name).imports.find(alias);
        if (found == symbols.at(module.name).imports.end())
            error("symbol", "unknown import alias: " + alias, where);
        return {found->second, name.substr(dot + 1)};
    }
    Json literal(const Expr &value) const
    {
        std::string type = value.op, text = value.text;
        if (type == "unary" && text == "-" && value.args.size() == 1 && value.args[0].op == "i64")
        {
            type = "i64";
            text = "-" + value.args[0].text;
        }
        if (type != "i64" && type != "bool" && type != "string")
            error("constant", "constant requires a literal", value.where);
        Json data;
        if (type == "i64")
        {
            int64_t exact = 0;
            auto parsed = std::from_chars(text.data(), text.data() + text.size(), exact);
            if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() ||
                std::to_string(exact) != text)
                error("integer", "noncanonical or out-of-range signed integer", value.where);
            data = str(text);
        }
        else if (type == "bool")
            data = Json(text == "true");
        else
            data = str(text);
        return Json(Json::Object{{"type", str(type)}, {"value", std::move(data)}});
    }
    Typed expression(const Expr &value, const Scope &scope)
    {
        if (value.op == "i64" || value.op == "bool" || value.op == "string" ||
            (value.op == "unary" && value.text == "-" && value.args[0].op == "i64"))
        {
            auto result = literal(value);
            auto type = result.at("type").string();
            auto object = result.object();
            object.emplace("op", str("literal"));
            return {type, node(std::move(object), value.where)};
        }
        if (value.op == "name")
        {
            auto found = scope.find(value.text);
            if (found != scope.end())
                return {found->second, node({{"op", str("local")},
                                             {"type", str(found->second)},
                                             {"name", str(value.text)}},
                                            value.where)};
            auto [mod, name] = target(value.text, value.where);
            auto constant = symbols.at(mod).constants.find(name);
            if (constant == symbols.at(mod).constants.end())
                error("symbol", "unknown value: " + value.text, value.where);
            auto type = constant->second.at("type").string();
            return {type, node({{"op", str("constant")},
                                {"type", str(type)},
                                {"symbol", str(mod + "." + name)}},
                               value.where)};
        }
        if (value.op == "call")
        {
            if (scope.contains(value.text))
                error("type", "local value is not callable: " + value.text, value.where);
            auto [mod, name] = target(value.text, value.where);
            auto found = symbols.at(mod).functions.find(name);
            if (found == symbols.at(mod).functions.end())
                error("symbol", "unknown function: " + value.text, value.where);
            const auto &function = *found->second;
            if (function.parameters.size() != value.args.size())
                error("arity", "function argument count mismatch", value.where);
            Json::Array arguments;
            for (size_t i = 0; i < value.args.size(); ++i)
            {
                auto actual = expression(value.args[i], scope);
                same(actual.type, function.parameters[i].type, value.args[i].where);
                arguments.push_back(std::move(actual.node));
            }
            return {function.type, node({{"op", str("call")},
                                         {"type", str(function.type)},
                                         {"symbol", str(mod + "." + name)},
                                         {"arguments", Json(std::move(arguments))}},
                                        value.where)};
        }
        if (value.op == "unary")
        {
            auto right = expression(value.args[0], scope);
            auto type = value.text == "!" ? "bool" : "i64";
            same(right.type, type, value.where);
            return {type, node({{"op", str(value.text == "!" ? "not" : "neg.checked")},
                                {"type", str(type)},
                                {"value", std::move(right.node)}},
                               value.where)};
        }
        auto left = expression(value.args[0], scope);
        auto right = expression(value.args[1], scope);
        const auto &op = value.text;
        std::string type, operation;
        if (op == "&&" || op == "||")
        {
            same(left.type, "bool", value.where);
            same(right.type, "bool", value.where);
            type = "bool";
            operation = op == "&&" ? "and.short-circuit" : "or.short-circuit";
        }
        else if (op == "==" || op == "!=")
        {
            if (left.type == "void")
                error("type", "void values cannot be compared", value.where);
            same(right.type, left.type, value.where);
            type = "bool";
            operation = op == "==" ? "equal" : "not-equal";
        }
        else
        {
            same(left.type, "i64", value.where);
            same(right.type, "i64", value.where);
            static const std::map<std::string, std::string, std::less<>> operations = {
                {"+", "add.checked"}, {"-", "sub.checked"}, {"*", "mul.checked"},
                {"/", "div.checked"}, {"%", "rem.checked"}, {"<", "less"},
                {"<=", "less-equal"}, {">", "greater"},     {">=", "greater-equal"}};
            operation = operations.at(op);
            type = (op == "<" || op == "<=" || op == ">" || op == ">=") ? "bool" : "i64";
        }
        return {type, node({{"op", str(operation)},
                            {"type", str(type)},
                            {"left", std::move(left.node)},
                            {"right", std::move(right.node)}},
                           value.where)};
    }
    std::pair<Json, bool> block(const std::vector<Statement> &body, Scope scope,
                                std::string_view result_type)
    {
        bool returned = false;
        Json::Array output;
        for (const auto &statement : body)
        {
            if (returned)
                error("unreachable", "statement follows unconditional return", statement.where);
            Json::Object result{{"op", str(statement.op)}};
            if (statement.op == "let")
            {
                if (scope.contains(statement.name) ||
                    symbols.at(module.name).constants.contains(statement.name) ||
                    symbols.at(module.name).functions.contains(statement.name) ||
                    symbols.at(module.name).imports.contains(statement.name))
                    error("duplicate", "binding shadows a visible name: " + statement.name,
                          statement.where);
                if (++bindings > 1024)
                    error("limit", "function binding limit", statement.where);
                auto value = expression(statement.expr[0], scope);
                same(value.type, statement.type, statement.where);
                scope.emplace(statement.name, statement.type);
                result.emplace("name", str(statement.name));
                result.emplace("type", str(statement.type));
                result.emplace("value", std::move(value.node));
            }
            else if (statement.op == "return")
            {
                if (statement.expr.empty())
                {
                    if (result_type != "void")
                        error("return", "non-void return needs a value", statement.where);
                }
                else
                {
                    auto value = expression(statement.expr[0], scope);
                    if (result_type == "void")
                        error("type", "void function cannot return a value", statement.where);
                    same(value.type, result_type, statement.where);
                    result.emplace("value", std::move(value.node));
                }
                returned = true;
            }
            else if (statement.op == "if")
            {
                auto condition = expression(statement.expr[0], scope);
                same(condition.type, "bool", statement.where);
                auto [yes, yes_return] = block(statement.yes, scope, result_type);
                auto [no, no_return] = block(statement.no, scope, result_type);
                returned = yes_return && no_return;
                result.emplace("condition", std::move(condition.node));
                result.emplace("then", std::move(yes));
                result.emplace("else", std::move(no));
            }
            else
            {
                if (statement.expr[0].op != "call")
                    error("type", "expression statement must call a void function",
                          statement.where);
                auto value = expression(statement.expr[0], scope);
                same(value.type, "void", statement.where);
                result.emplace("value", std::move(value.node));
            }
            output.push_back(node(std::move(result), statement.where));
        }
        return {Json(std::move(output)), returned};
    }
};
void bound_output(const Json &value, size_t &remaining, size_t depth = 0)
{
    if (!remaining || depth > 64)
        fail("limit", "expanded compiler IR node/depth limit");
    --remaining;
    if (auto array = std::get_if<Json::Array>(&value.value))
        for (const auto &child : *array)
            bound_output(child, remaining, depth + 1);
    if (auto object = std::get_if<Json::Object>(&value.value))
        for (const auto &[key, child] : *object)
        {
            (void)key;
            bound_output(child, remaining, depth + 1);
        }
}
} // namespace
Json check_modules(std::vector<Module> modules)
{
    std::sort(modules.begin(), modules.end(),
              [](const auto &a, const auto &b) { return a.name < b.name; });
    std::map<std::string, Symbols, std::less<>> symbols;
    std::map<std::string, const Module *, std::less<>> by_name;
    size_t functions = 0, nodes = 0;
    Json::Object source_map;
    for (const auto &module : modules)
    {
        if (!by_name.emplace(module.name, &module).second)
            module.source.fail("duplicate", "duplicate module: " + module.name, module.where);
        auto &names = symbols[module.name];
        std::set<std::string, std::less<>> used;
        auto unique = [&](const std::string &name, Span where)
        {
            if (!used.insert(name).second)
                module.source.fail("duplicate", "duplicate module symbol: " + name, where);
        };
        for (const auto &import : module.imports)
        {
            unique(import.alias, import.where);
            names.imports.emplace(import.alias, import.module);
        }
        Checker checker{module, symbols, source_map, nodes, "$constant"};
        for (const auto &constant : module.constants)
        {
            unique(constant.name, constant.where);
            auto value = checker.literal(constant.value);
            checker.same(value.at("type").string(), constant.type, constant.where);
            auto object = value.object();
            object.emplace("op", str("literal"));
            names.constants.emplace(constant.name,
                                    checker.node(std::move(object), constant.value.where));
        }
        for (const auto &fn : module.functions)
        {
            unique(fn.name, fn.where);
            if (++functions > 1024)
                module.source.fail("limit", "project function limit", fn.where);
            names.functions.emplace(fn.name, &fn);
        }
    }
    std::map<std::string, int, std::less<>> state;
    std::function<void(const Module &)> visit = [&](const Module &module)
    {
        state[module.name] = 1;
        for (const auto &[alias, target] : symbols.at(module.name).imports)
        {
            (void)alias;
            auto import = std::find_if(module.imports.begin(), module.imports.end(),
                                       [&](const Import &i) { return i.module == target; });
            if (!by_name.contains(target))
                module.source.fail("module", "missing imported module: " + target, import->where);
            if (state[target] == 1)
                module.source.fail("cycle", "module import cycle: " + target, import->where);
            if (state[target] == 0)
                visit(*by_name.at(target));
        }
        state[module.name] = 2;
    };
    for (const auto &module : modules)
        if (state[module.name] == 0)
            visit(module);
    Json::Array output, source_files;
    for (const auto &module : modules)
    {
        const auto &names = symbols.at(module.name);
        Json::Object imports, constants;
        Json::Array functions_ir;
        for (const auto &[alias, target] : names.imports)
            imports.emplace(alias, str(target));
        for (const auto &[name, value] : names.constants)
            constants.emplace(name, value);
        for (const auto &[name, fn] : names.functions)
        {
            Checker checker{module, symbols, source_map, nodes, name};
            Checker::Scope scope;
            Json::Array parameters;
            for (const auto &parameter : fn->parameters)
            {
                if (names.constants.contains(parameter.name) ||
                    names.functions.contains(parameter.name) ||
                    names.imports.contains(parameter.name) ||
                    !scope.emplace(parameter.name, parameter.type).second)
                    module.source.fail("duplicate",
                                       "parameter shadows a visible name: " + parameter.name,
                                       parameter.where);
                parameters.push_back(checker.node({{"op", str("parameter")},
                                                   {"name", str(parameter.name)},
                                                   {"type", str(parameter.type)}},
                                                  parameter.where));
            }
            checker.bindings = scope.size();
            auto [body, returns] = checker.block(fn->body, scope, fn->type);
            if (fn->type != "void" && !returns)
                module.source.fail("return", "non-void function may fall through", fn->where);
            functions_ir.push_back(checker.node({{"op", str("function")},
                                                 {"name", str(name)},
                                                 {"return_type", str(fn->type)},
                                                 {"parameters", Json(std::move(parameters))},
                                                 {"body", std::move(body)}},
                                                fn->where));
        }
        output.emplace_back(Json::Object{{"name", str(module.name)},
                                         {"path", str(module.source.path)},
                                         {"imports", Json(std::move(imports))},
                                         {"constants", Json(std::move(constants))},
                                         {"functions", Json(std::move(functions_ir))}});
        source_files.emplace_back(
            Json::Object{{"path", str(module.source.path)},
                         {"sha256", str(resources::resource_digest(module.source.text))}});
    }
    Json result(Json::Object{{"format", Json(1.0)},
                             {"mode", str("offline-typed-ir")},
                             {"language", str("neonforge-script-1")},
                             {"compiler_version", str("0.1.9-dev.1")},
                             {"modules", Json(std::move(output))},
                             {"source_files", Json(std::move(source_files))},
                             {"source_map", Json(std::move(source_map))},
                             {"engine_adapter_ready", Json(false)},
                             {"game_tested", Json(false)}});
    size_t remaining = 262143;
    bound_output(result, remaining);
    auto encoded = to_json(result);
    if (encoded.size() > 16 * 1048576)
        fail("limit", "expanded compiler IR byte limit");
    std::get<Json::Object>(result.value)
        .emplace("cache_key", str(resources::resource_digest(encoded)));
    if (to_json(result).size() > 16 * 1048576)
        fail("limit", "expanded compiler IR byte limit");
    return result;
}
} // namespace nf::compiler::detail
namespace nf::compiler
{
Json compile_project(const Json &project)
{
    using namespace detail;
    try
    {
        if (to_json(project).size() > 1048576)
            fail("limit", "compiler project exceeds 1 MiB");
        for (const auto &[key, value] : project.object())
        {
            (void)value;
            if (key != "format" && key != "files")
                fail("project", "unknown project field: " + key);
        }
        if (!nf::data::detail::exact_small_integer(project.at("format"), 1))
            fail("project", "unsupported compiler project format");
        const auto &files = project.at("files").array();
        if (files.empty() || files.size() > 64)
            fail("limit", "compiler requires 1..64 source files");
        std::vector<Source> sources;
        std::set<std::string, std::less<>> paths;
        size_t total = 0, tokens = 131072;
        for (const auto &file : files)
        {
            for (const auto &[key, value] : file.object())
            {
                (void)value;
                if (key != "path" && key != "source")
                    fail("project", "unknown source-file field: " + key);
            }
            auto path = file.at("path").string();
            if (!safe_relative_path(path) || !path.ends_with(".nfs"))
                fail("path", "source path must be a safe relative .nfs path");
            for (char c : path)
                if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '/' || c == '.' ||
                      c == '_' || c == '-'))
                    fail("path", "source path must use canonical lowercase ASCII");
            if (!paths.insert(path).second)
                fail("duplicate", "duplicate source path: " + path);
            auto text = file.at("source").string();
            if (text.size() > 1048576 - total)
                fail("limit", "source byte limit");
            total += text.size();
            sources.push_back({std::move(path), std::move(text), {}});
        }
        std::sort(sources.begin(), sources.end(),
                  [](const auto &a, const auto &b) { return a.path < b.path; });
        std::vector<Module> modules;
        for (auto &source : sources)
            modules.push_back(parse(std::move(source), tokens));
        return check_modules(std::move(modules));
    }
    catch (const std::bad_variant_access &)
    {
        fail("project", "wrong JSON kind in compiler project");
    }
    catch (const std::out_of_range &)
    {
        fail("project", "missing required compiler project field");
    }
    catch (const std::invalid_argument &e)
    {
        fail("project", e.what());
    }
}
} // namespace nf::compiler
