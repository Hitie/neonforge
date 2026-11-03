#pragma once
#include "compiler.hpp"
#include <set>
namespace nf::compiler::detail
{
struct Span
{
    size_t start = 0, end = 0;
};
struct Source
{
    std::string path, text;
    std::vector<size_t> lines;
    Json span(Span) const;
    [[noreturn]] void fail(std::string code, std::string message, Span where) const;
};
struct Expr
{
    std::string op, text;
    Span where;
    std::vector<Expr> args;
    size_t height = 1;
};
struct Statement
{
    std::string op, name, type;
    Span where;
    std::vector<Expr> expr;
    std::vector<Statement> yes, no;
};
struct Parameter
{
    std::string name, type;
    Span where;
};
struct Function
{
    std::string name, type;
    Span where;
    std::vector<Parameter> parameters;
    std::vector<Statement> body;
};
struct Import
{
    std::string module, alias;
    Span where;
};
struct Constant
{
    std::string name, type;
    Expr value;
    Span where;
};
struct Module
{
    Source source;
    std::string name;
    Span where;
    std::vector<Import> imports;
    std::vector<Constant> constants;
    std::vector<Function> functions;
};
Module parse(Source source, size_t &remaining_tokens);
std::vector<Source> project_sources(const Json &project);
Json check_modules(std::vector<Module> modules);
inline Json str(std::string value) { return Json(std::move(value)); }
inline Json count(size_t value) { return str(std::to_string(value)); }
[[noreturn]] inline void fail(std::string code, std::string message)
{
    if (message.size() > 2048)
        message.resize(2048);
    while (!valid_utf8(message))
        message.pop_back();
    throw CompileError(Json(Json::Object{{"code", str(std::move(code))},
                                         {"message", str(std::move(message))},
                                         {"span", Json(nullptr)}}));
}
} // namespace nf::compiler::detail
