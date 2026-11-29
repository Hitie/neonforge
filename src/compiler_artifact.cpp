#include "compiler_internal.hpp"
#include "data_internal.hpp"
#include "resource_model.hpp"
#include <algorithm>
#include <charconv>

namespace nf::compiler
{
namespace
{
using namespace detail;
void require(bool value, std::string message)
{
    if (!value)
        fail("artifact", std::move(message));
}
bool identifier(std::string_view name)
{
    static const std::set<std::string, std::less<>> reserved = {
        "module", "import", "as",    "fn",  "const", "let",    "if",  "else",
        "return", "true",   "false", "i64", "bool",  "string", "void"};
    auto alpha = [](char c)
    { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
    return !name.empty() && name.size() <= 128 && alpha(name[0]) && !reserved.contains(name) &&
           std::all_of(name.begin(), name.end(),
                       [&](char c) { return alpha(c) || (c >= '0' && c <= '9'); });
}
std::string name(const Json &value)
{
    auto text = value.string();
    require(identifier(text), "invalid IR identifier");
    return text;
}
std::string module_name(const Json &value)
{
    auto text = value.string();
    require(!text.empty() && text.size() <= 128, "invalid IR module name");
    size_t start = 0;
    do
    {
        auto end = text.find('.', start);
        require(
            identifier(std::string_view(text).substr(start, end == text.npos ? end : end - start)),
            "invalid IR module name");
        if (end == text.npos)
            break;
        start = end + 1;
    } while (true);
    return text;
}
std::string type(const Json &value, bool allow_void = false)
{
    auto result = value.string();
    require(result == "i64" || result == "bool" || result == "string" ||
                (allow_void && result == "void"),
            "invalid IR type");
    return result;
}
size_t offset(const Json &value)
{
    const auto &text = value.string();
    size_t result = 0;
    auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
    require(!text.empty() && parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() &&
                std::to_string(result) == text,
            "invalid IR source offset");
    return result;
}
struct Reader
{
    Module module;
    const Json &locations;
    std::set<std::string, std::less<>> &used;
    Span span(const Json &node)
    {
        const auto &id = node.at("id").string();
        require(used.size() < 65536 && used.insert(id).second,
                "duplicate or excessive IR node IDs");
        const auto &location = locations.at(id);
        require(location.at("file").string() == module.source.path, "IR source file mismatch");
        Span result{offset(location.at("start")), offset(location.at("end"))};
        require(result.start <= result.end && result.end <= module.source.text.size(),
                "IR source range outside file");
        auto boundary = [&](size_t at)
        {
            return at == module.source.text.size() ||
                   (static_cast<unsigned char>(module.source.text[at]) & 0xc0) != 0x80;
        };
        require(boundary(result.start) && boundary(result.end), "IR source range splits UTF-8");
        require(to_json(location) == to_json(module.source.span(result)),
                "IR source location mismatch");
        return result;
    }
    std::string target(const Json &value)
    {
        const auto &symbol = value.string();
        const auto dot = symbol.rfind('.');
        require(dot != symbol.npos && identifier(std::string_view(symbol).substr(dot + 1)),
                "invalid IR symbol");
        auto owner = symbol.substr(0, dot), member = symbol.substr(dot + 1);
        if (owner == module.name)
            return member;
        for (const auto &import : module.imports)
            if (import.module == owner)
                return import.alias + "." + member;
        fail("artifact", "IR symbol is outside direct imports");
    }
    Expr expression(const Json &node, size_t depth = 0)
    {
        require(depth < 128, "IR expression depth limit");
        Expr result;
        result.where = span(node);
        const auto &op = node.at("op").string();
        if (op == "literal")
        {
            result.op = type(node.at("type"));
            if (result.op == "bool")
                result.text = node.at("value").boolean() ? "true" : "false";
            else
                result.text = node.at("value").string();
            if (result.op == "string")
                require(result.text.size() <= 16384 && result.text.find('\0') == result.text.npos,
                        "invalid IR string literal");
        }
        else if (op == "local")
        {
            result.op = "name";
            result.text = name(node.at("name"));
        }
        else if (op == "constant")
        {
            result.op = "name";
            result.text = target(node.at("symbol"));
        }
        else if (op == "call")
        {
            result.op = "call";
            result.text = target(node.at("symbol"));
            require(node.at("arguments").array().size() <= 64, "IR argument limit");
            for (const auto &arg : node.at("arguments").array())
                result.args.push_back(expression(arg, depth + 1));
        }
        else if (op == "not" || op == "neg.checked")
        {
            result.op = "unary";
            result.text = op == "not" ? "!" : "-";
            result.args.push_back(expression(node.at("value"), depth + 1));
        }
        else
        {
            static const std::map<std::string, std::string, std::less<>> operators = {
                {"add.checked", "+"},      {"sub.checked", "-"}, {"mul.checked", "*"},
                {"div.checked", "/"},      {"rem.checked", "%"}, {"less", "<"},
                {"less-equal", "<="},      {"greater", ">"},     {"greater-equal", ">="},
                {"equal", "=="},           {"not-equal", "!="},  {"and.short-circuit", "&&"},
                {"or.short-circuit", "||"}};
            require(operators.contains(op), "unknown IR operation");
            result.op = "binary";
            result.text = operators.at(op);
            result.args.push_back(expression(node.at("left"), depth + 1));
            result.args.push_back(expression(node.at("right"), depth + 1));
        }
        return result;
    }
    std::vector<Statement> block(const Json &body, size_t depth = 0)
    {
        require(depth < 128, "IR block depth limit");
        std::vector<Statement> result;
        for (const auto &node : body.array())
        {
            Statement item;
            item.where = span(node);
            item.op = node.at("op").string();
            if (item.op == "let")
            {
                item.name = name(node.at("name"));
                item.type = type(node.at("type"));
                item.expr.push_back(expression(node.at("value")));
            }
            else if (item.op == "return")
            {
                if (node.object().contains("value"))
                    item.expr.push_back(expression(node.at("value")));
            }
            else if (item.op == "if")
            {
                item.expr.push_back(expression(node.at("condition")));
                item.yes = block(node.at("then"), depth + 1);
                item.no = block(node.at("else"), depth + 1);
            }
            else
            {
                require(item.op == "evaluate", "unknown IR statement");
                item.expr.push_back(expression(node.at("value")));
            }
            result.push_back(std::move(item));
        }
        return result;
    }
    Module read(const Json &ir)
    {
        module.name = module_name(ir.at("name"));
        for (const auto &[alias, target] : ir.at("imports").object())
        {
            require(identifier(alias), "invalid IR import alias");
            module.imports.push_back({module_name(target), alias, {0, 0}});
        }
        for (const auto &[key, value] : ir.at("constants").object())
        {
            require(identifier(key) && value.at("op").string() == "literal", "invalid IR constant");
            auto expr = expression(value);
            module.constants.push_back({key, type(value.at("type")), std::move(expr), {0, 0}});
        }
        std::sort(module.constants.begin(), module.constants.end(), [](const auto &a, const auto &b)
                  { return a.value.where.start < b.value.where.start; });
        for (const auto &value : ir.at("functions").array())
        {
            require(value.at("op").string() == "function", "invalid IR function");
            Function fn;
            fn.where = span(value);
            fn.name = name(value.at("name"));
            fn.type = type(value.at("return_type"), true);
            require(value.at("parameters").array().size() <= 64, "IR parameter limit");
            for (const auto &parameter : value.at("parameters").array())
            {
                require(parameter.at("op").string() == "parameter", "invalid IR parameter");
                fn.parameters.push_back(
                    {name(parameter.at("name")), type(parameter.at("type")), span(parameter)});
            }
            fn.body = block(value.at("body"));
            module.functions.push_back(std::move(fn));
        }
        return std::move(module);
    }
};
Json recheck(const Json &plan, const Json &project)
{
    auto sources = project_sources(project);
    const auto &modules = plan.at("modules").array();
    require(sources.size() == modules.size(), "IR source/module count mismatch");
    std::set<std::string, std::less<>> paths, used;
    std::vector<Module> decoded;
    for (const auto &ir : modules)
    {
        const auto &path = ir.at("path").string();
        require(paths.insert(path).second, "duplicate IR source path");
        auto source = std::find_if(sources.begin(), sources.end(),
                                   [&](const auto &s) { return s.path == path; });
        require(source != sources.end(), "unknown IR source path");
        Reader reader{{}, plan.at("source_map"), used};
        reader.module.source = *source;
        auto &text = reader.module.source.text;
        require(valid_utf8(text) && text.find('\0') == text.npos, "invalid artifact source");
        reader.module.source.lines = {0};
        for (size_t i = 0; i < text.size(); ++i)
            if (text[i] == '\n')
                reader.module.source.lines.push_back(i + 1);
        decoded.push_back(reader.read(ir));
    }
    auto expected = check_modules(std::move(decoded));
    require(to_json(expected) == to_json(plan), "IR differs from checked canonical output");
    return expected;
}
} // namespace
Json make_artifact(std::string_view source)
{
    auto ir = compile_project(parse_json_exact(source));
    Json result(Json::Object{{"format", Json(1.0)},
                             {"kind", str("neonforge-compiler-artifact")},
                             {"compiler_version", str(std::string(compiler_version))},
                             {"source_json", str(std::string(source))},
                             {"input_sha256", str(resources::resource_digest(source))},
                             {"ir", std::move(ir)}});
    std::string encoded;
    try
    {
        encoded = to_json(result);
    }
    catch (const std::invalid_argument &)
    {
        fail("limit", "compiler artifact JSON nesting limit");
    }
    require(encoded.size() + 80 <= artifact_byte_limit, "artifact byte limit");
    std::get<Json::Object>(result.value)
        .emplace("sha256", str(resources::resource_digest(encoded)));
    return result;
}
Json load_artifact(std::string_view source)
{
    try
    {
        auto result = parse_json_exact_limited(source, artifact_byte_limit, 270336);
        auto root = result.object();
        require(root.size() == 7 && root.contains("format") && root.contains("kind") &&
                    root.contains("compiler_version") && root.contains("source_json") &&
                    root.contains("input_sha256") && root.contains("ir") && root.contains("sha256"),
                "invalid artifact fields");
        require(nf::data::detail::exact_small_integer(result.at("format"), 1) &&
                    result.at("kind").string() == "neonforge-compiler-artifact" &&
                    result.at("compiler_version").string() == compiler_version,
                "unsupported compiler artifact version");
        const auto checksum = result.at("sha256").string();
        root.erase("sha256");
        require(resources::resource_digest(to_json(Json(std::move(root)))) == checksum,
                "artifact checksum mismatch");
        const auto &project = result.at("source_json").string();
        require(resources::resource_digest(project) == result.at("input_sha256").string(),
                "artifact input checksum mismatch");
        auto checked = recheck(result.at("ir"), parse_json_exact(project));
        std::get<Json::Object>(result.value).at("ir") = std::move(checked);
        return result;
    }
    catch (const CompileError &)
    {
        throw;
    }
    catch (const std::exception &)
    {
        fail("artifact", "malformed compiler artifact");
    }
}
} // namespace nf::compiler
