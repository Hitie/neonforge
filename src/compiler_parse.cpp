#include "compiler_internal.hpp"
#include <algorithm>
namespace nf::compiler
{
CompileError::CompileError(Json diagnostic)
    : std::logic_error(diagnostic.at("message").string()), diagnostic_(std::move(diagnostic))
{
}
namespace detail
{
Json Source::span(Span at) const
{
    auto position = [&](size_t offset)
    {
        auto line = std::upper_bound(lines.begin(), lines.end(), offset) - lines.begin();
        return std::pair<size_t, size_t>{static_cast<size_t>(line),
                                         offset - lines[static_cast<size_t>(line) - 1] + 1};
    };
    auto [line, column] = position(at.start);
    auto [end_line, end_column] = position(at.end);
    return Json(Json::Object{{"file", str(path)},
                             {"start", count(at.start)},
                             {"end", count(at.end)},
                             {"line", count(line)},
                             {"column", count(column)},
                             {"end_line", count(end_line)},
                             {"end_column", count(end_column)}});
}
void Source::fail(std::string code, std::string message, Span where) const
{
    if (message.size() > 2048)
        message.resize(2048);
    while (!valid_utf8(message))
        message.pop_back();
    throw CompileError(Json(Json::Object{{"code", str(std::move(code))},
                                         {"message", str(std::move(message))},
                                         {"span", span(where)}}));
}
namespace
{
bool alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool digit(char c) { return c >= '0' && c <= '9'; }
const std::set<std::string, std::less<>> keywords = {"module", "import", "as",   "fn",     "const",
                                                     "let",    "if",     "else", "return", "true",
                                                     "false",  "i64",    "bool", "string", "void"};
struct Token
{
    std::string kind, text;
    Span where;
};
struct Parser
{
    Module module;
    std::vector<Token> tokens;
    size_t index = 0, depth = 0;
    Token &peek() { return tokens[index]; }
    Token take()
    {
        auto token = peek();
        if (index + 1 < tokens.size())
            ++index;
        return token;
    }
    bool is(std::string_view value)
    {
        return (peek().kind == "symbol" || peek().kind == "keyword") && peek().text == value;
    }
    bool accept(std::string_view value)
    {
        if (!is(value))
            return false;
        take();
        return true;
    }
    Token expect(std::string_view value)
    {
        if (!is(value))
            error("expected '" + std::string(value) + "'");
        return take();
    }
    [[noreturn]] void error(std::string message)
    {
        module.source.fail("parse", std::move(message), peek().where);
    }
    Token identifier()
    {
        if (peek().kind != "id")
            error("expected identifier");
        return take();
    }
    std::string type(bool allow_void = false)
    {
        auto token = take();
        if (token.kind != "keyword" ||
            (token.text != "i64" && token.text != "bool" && token.text != "string" &&
             !(allow_void && token.text == "void")))
            module.source.fail("type", "expected supported type", token.where);
        return token.text;
    }
    void enter()
    {
        if (++depth > 128)
            module.source.fail("limit", "parser nesting limit", peek().where);
    }
    std::string dotted()
    {
        auto name = identifier().text;
        while (accept("."))
        {
            name += '.' + identifier().text;
            if (name.size() > 128)
                error("module name limit");
        }
        return name;
    }
    void lex(size_t &remaining)
    {
        const auto &source = module.source.text;
        size_t p = 0;
        while (p < source.size())
        {
            size_t begin = p;
            char c = source[p];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
            {
                ++p;
                continue;
            }
            if (source.compare(p, 2, "//") == 0)
            {
                while (p < source.size() && source[p] != '\n')
                    ++p;
                continue;
            }
            if (source.compare(p, 2, "/*") == 0)
            {
                auto end = source.find("*/", p + 2);
                if (end == source.npos)
                    module.source.fail("lex", "unterminated comment", {p, source.size()});
                p = end + 2;
                continue;
            }
            std::string kind, text;
            if (alpha(c))
            {
                ++p;
                while (p < source.size() && (alpha(source[p]) || digit(source[p])))
                    ++p;
                text = source.substr(begin, p - begin);
                if (text.size() > 128)
                    module.source.fail("limit", "identifier byte limit", {begin, p});
                kind = keywords.contains(text) ? "keyword" : "id";
            }
            else if (digit(c))
            {
                ++p;
                while (p < source.size() && digit(source[p]))
                    ++p;
                text = source.substr(begin, p - begin);
                kind = "integer";
                if (text.size() > 19 || (text.size() > 1 && text[0] == '0'))
                    module.source.fail("integer", "noncanonical or out-of-range integer",
                                       {begin, p});
            }
            else if (c == '"')
            {
                ++p;
                bool closed = false;
                while (p < source.size())
                {
                    if (source[p] == '"')
                    {
                        ++p;
                        closed = true;
                        break;
                    }
                    if (source[p] == '\\')
                    {
                        ++p;
                        if (p < source.size())
                            ++p;
                    }
                    else
                        ++p;
                }
                if (!closed)
                    module.source.fail("string", "unterminated string", {begin, p});
                try
                {
                    text = parse_json(source.substr(begin, p - begin)).string();
                }
                catch (const std::exception &)
                {
                    module.source.fail("string", "invalid JSON string escape or character",
                                       {begin, p});
                }
                if (text.size() > 16384 || text.find('\0') != text.npos)
                    module.source.fail("string", "string byte limit or NUL", {begin, p});
                kind = "string";
            }
            else
            {
                auto pair = source.substr(p, 2);
                if (pair == "->" || pair == "==" || pair == "!=" || pair == "<=" || pair == ">=" ||
                    pair == "&&" || pair == "||")
                {
                    p += 2;
                    text = pair;
                }
                else if (std::string_view("{}();,:.+-*/%!<>=").find(c) != std::string_view::npos)
                {
                    ++p;
                    text = std::string(1, c);
                }
                else
                    module.source.fail("lex", "unexpected source character", {p, p + 1});
                kind = "symbol";
            }
            if (!remaining)
                module.source.fail("limit", "project token limit", {begin, p});
            --remaining;
            tokens.push_back({std::move(kind), std::move(text), {begin, p}});
        }
        tokens.push_back({"eof", "", {p, p}});
    }
    static int precedence(std::string_view op)
    {
        if (op == "||")
            return 1;
        if (op == "&&")
            return 2;
        if (op == "==" || op == "!=")
            return 3;
        if (op == "<" || op == "<=" || op == ">" || op == ">=")
            return 4;
        if (op == "+" || op == "-")
            return 5;
        if (op == "*" || op == "/" || op == "%")
            return 6;
        return 0;
    }
    Expr expression(int minimum = 1)
    {
        enter();
        auto token = take();
        Expr value;
        if (token.kind == "symbol" && (token.text == "!" || token.text == "-"))
        {
            auto right = expression(7);
            value = {"unary", token.text, {token.where.start, right.where.end}, {std::move(right)}};
        }
        else if (token.kind == "symbol" && token.text == "(")
        {
            value = expression();
            auto end = expect(")");
            value.where = {token.where.start, end.where.end};
        }
        else if (token.kind == "integer" || token.kind == "string" || token.text == "true" ||
                 token.text == "false")
            value = {token.kind == "integer"  ? "i64"
                     : token.kind == "string" ? "string"
                                              : "bool",
                     token.text,
                     token.where,
                     {}};
        else if (token.kind == "id")
        {
            std::string name = token.text;
            if (accept("."))
                name += '.' + identifier().text;
            value = {"name", name, {token.where.start, tokens[index - 1].where.end}, {}};
            if (accept("("))
            {
                value.op = "call";
                if (!is(")"))
                    do
                    {
                        if (value.args.size() >= 64)
                            error("call argument limit");
                        value.args.push_back(expression());
                    } while (accept(","));
                value.where.end = expect(")").where.end;
            }
        }
        else
            module.source.fail("parse", "expected expression", token.where);
        for (const auto &child : value.args)
            value.height = std::max(value.height, child.height + 1);
        if (value.height > 128)
            module.source.fail("limit", "expression nesting limit", value.where);
        while (true)
        {
            int power = peek().kind == "symbol" ? precedence(peek().text) : 0;
            if (power < minimum)
                break;
            auto op = take();
            auto right = expression(power + 1);
            auto where = Span{value.where.start, right.where.end};
            auto height = std::max(value.height, right.height) + 1;
            if (height > 128)
                module.source.fail("limit", "expression nesting limit", where);
            value = {"binary", op.text, where, {std::move(value), std::move(right)}};
            value.height = height;
            // Bound left-associated tree depth too; recursive parser depth alone does not.
            if (++left_nodes_ > 65536)
                module.source.fail("limit", "expression node limit", where);
        }
        --depth;
        return value;
    }
    size_t left_nodes_ = 0;
    std::vector<Statement> block()
    {
        enter();
        expect("{");
        std::vector<Statement> output;
        while (!is("}"))
        {
            if (peek().kind == "eof")
                error("unterminated block");
            auto start = peek().where.start;
            Statement item;
            if (accept("let"))
            {
                item.op = "let";
                item.name = identifier().text;
                expect(":");
                item.type = type();
                expect("=");
                item.expr.push_back(expression());
                expect(";");
            }
            else if (accept("return"))
            {
                item.op = "return";
                if (!is(";"))
                    item.expr.push_back(expression());
                expect(";");
            }
            else if (accept("if"))
            {
                item.op = "if";
                expect("(");
                item.expr.push_back(expression());
                expect(")");
                item.yes = block();
                if (accept("else"))
                    item.no = block();
            }
            else
            {
                item.op = "evaluate";
                item.expr.push_back(expression());
                expect(";");
            }
            item.where = {start, tokens[index - 1].where.end};
            output.push_back(std::move(item));
        }
        expect("}");
        --depth;
        return output;
    }
    Module run(size_t &remaining)
    {
        lex(remaining);
        auto begin = expect("module");
        module.name = dotted();
        module.where = {begin.where.start, expect(";").where.end};
        while (accept("import"))
        {
            auto start = tokens[index - 1].where.start;
            auto name = dotted();
            expect("as");
            auto alias = identifier().text;
            auto end = expect(";");
            module.imports.push_back({name, alias, {start, end.where.end}});
        }
        while (peek().kind != "eof")
        {
            auto start = peek().where.start;
            if (accept("const"))
            {
                auto name = identifier().text;
                expect(":");
                auto value_type = type();
                expect("=");
                auto value = expression();
                auto end = expect(";");
                module.constants.push_back(
                    {name, value_type, std::move(value), {start, end.where.end}});
            }
            else
            {
                expect("fn");
                Function fn;
                fn.name = identifier().text;
                expect("(");
                if (!is(")"))
                    do
                    {
                        auto name = identifier();
                        expect(":");
                        auto pt = type();
                        if (fn.parameters.size() >= 64)
                            module.source.fail("limit", "parameter limit", name.where);
                        fn.parameters.push_back({name.text, pt, name.where});
                    } while (accept(","));
                expect(")");
                expect("->");
                fn.type = type(true);
                fn.body = block();
                fn.where = {start, tokens[index - 1].where.end};
                module.functions.push_back(std::move(fn));
                if (module.functions.size() > 1024)
                    module.source.fail("limit", "function count limit", module.where);
            }
        }
        return std::move(module);
    }
};
} // namespace
Module parse(Source source, size_t &remaining_tokens)
{
    source.lines = {0};
    for (size_t i = 0; i < source.text.size(); ++i)
        if (source.text[i] == '\n')
            source.lines.push_back(i + 1);
    if (!valid_utf8(source.text) || source.text.find('\0') != source.text.npos)
        source.fail("lex", "source must be UTF-8 without NUL", {0, 0});
    Parser parser;
    parser.module.source = std::move(source);
    return parser.run(remaining_tokens);
}
} // namespace detail
} // namespace nf::compiler
