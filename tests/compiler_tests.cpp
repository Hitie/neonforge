#include "compiler.hpp"
#include "resource_model.hpp"
#include "test.hpp"
#include <algorithm>
#include <thread>
using namespace nf;
using namespace nf::compiler;
Json project(std::string source)
{
    return Json(Json::Object{
        {"format", Json(1.0)},
        {"files", Json(Json::Array{Json(Json::Object{{"path", Json(std::string("src/main.nfs"))},
                                                     {"source", Json(std::move(source))}})})}});
}
Json compile(std::string source) { return compile_project(project(std::move(source))); }
void bad(std::string source, std::string code)
{
    try
    {
        compile(std::move(source));
        CHECK(false);
    }
    catch (const CompileError &e)
    {
        CHECK(e.diagnostic().at("code").string() == code);
    }
}
const Json &function(const Json &ir, size_t module = 0, size_t fn = 0)
{
    return ir.at("modules").array()[module].at("functions").array()[fn];
}
TEST(compiler_typed_ir_precedence_and_short_circuit)
{
    auto ir = compile("module demo; fn run(x:i64)->i64 { let y:i64 = x + 2 * 3; if (true || false "
                      "&& false) { return y; } else { return 0; } }");
    const auto &body = function(ir).at("body").array();
    CHECK(body[0].at("value").at("op").string() == "add.checked");
    CHECK(body[0].at("value").at("right").at("op").string() == "mul.checked");
    auto condition = body[1].at("condition");
    CHECK(condition.at("op").string() == "or.short-circuit");
    CHECK(condition.at("right").at("op").string() == "and.short-circuit");
    CHECK(!ir.at("engine_adapter_ready").boolean());
    CHECK(ir.at("source_map").object().size() >= 10);
}
TEST(compiler_exact_limits_and_unicode_strings)
{
    auto ir = compile("module demo; const minimum:i64 = -9223372036854775808; const title:string = "
                      "\"夜🌃\"; fn max()->i64 { return 9223372036854775807; }");
    CHECK(ir.at("modules").array()[0].at("constants").at("minimum").at("value").string() ==
          "-9223372036854775808");
    CHECK(function(ir).at("body").array()[0].at("value").at("value").string() ==
          "9223372036854775807");
    bad("module demo; const x:i64 = 9223372036854775808;", "integer");
    bad("module demo; const x:i64 = -9223372036854775809;", "integer");
    bad("module demo; const x:i64 = 01;", "integer");
    bad("module demo; const x:string = \"\\u0000\";", "string");
}
TEST(compiler_types_calls_and_all_bodies)
{
    compile("module demo; fn first(n:i64)->i64 { return second(n); } fn second(n:i64)->i64 { if(n "
            "== 0){return 0;} return first(n-1); }");
    bad("module demo; fn bad()->i64 { return true; }", "type");
    bad("module demo; fn bad()->i64 { return missing(); }", "symbol");
    bad("module demo; fn a(x:i64)->i64{return x;} fn b()->i64{return a(false);}", "type");
    bad("module demo; fn a(x:i64)->i64{return x;} fn b()->i64{return a();}", "arity");
    bad("module demo; fn a()->bool{return 1 && true;}", "type");
    bad("module demo; fn a()->bool{return \"x\" < \"y\";}", "type");
}
TEST(compiler_scope_and_return_paths)
{
    compile("module demo; fn ok(x:bool)->i64 { if(x){let n:i64=1;return n;}else{let n:i64=2;return "
            "n;} } fn nothing()->void{return;}");
    bad("module demo; fn a(x:bool)->i64{if(x){return 1;}}", "return");
    bad("module demo; fn a()->i64{return 1; return 2;}", "unreachable");
    bad("module demo; fn a(x:i64)->i64{let x:i64=2;return x;}", "duplicate");
    bad("module demo; fn a()->i64{if(true){let n:i64=1;}return n;}", "symbol");
    bad("module demo; fn a()->void{return 1;}", "type");
    bad("module demo; fn a()->i64{return;}", "return");
}
TEST(compiler_modules_direct_aliases_and_determinism)
{
    auto p = project(
        "module demo.main; import demo.math as math; fn answer()->i64{return math.twice(21);}");
    auto &files = std::get<Json::Array>(std::get<Json::Object>(p.value).at("files").value);
    files.push_back(Json(Json::Object{
        {"path", Json(std::string("src/math.nfs"))},
        {"source", Json(std::string("module demo.math; fn twice(x:i64)->i64{return x*2;}"))}}));
    auto first = to_json(compile_project(p));
    std::reverse(files.begin(), files.end());
    CHECK(to_json(compile_project(p)) == first);
    auto missing = project("module demo; import missing as m; fn run()->i64{return 1;}");
    rejects<CompileError>([&] { compile_project(missing); });
    auto cycle = p;
    auto &list = std::get<Json::Array>(std::get<Json::Object>(cycle.value).at("files").value);
    std::get<Json::Object>(list[0].value).at("source") = Json(
        std::string("module demo.math; import demo.main as main; fn twice(x:i64)->i64{return x;}"));
    rejects<CompileError>([&] { compile_project(cycle); });
}
TEST(compiler_precise_span_and_lexical_errors)
{
    try
    {
        compile("module demo;\r\nfn bad()->i64 { return absent; }");
        CHECK(false);
    }
    catch (const CompileError &e)
    {
        const auto &span = e.diagnostic().at("span");
        CHECK(span.at("line").string() == "2");
        CHECK(span.at("column").string() == "24");
        CHECK(span.at("start").string() == "37");
        CHECK(span.at("end").string() == "43");
    }
    bad("module demo; /* unfinished", "lex");
    bad("module demo; fn x()->i64{return 1", "parse");
    bad("module demo; const x:string=\"\\q\";", "string");
    bad("module demo; fn x()->i64{return @;}", "lex");
    auto p = project(std::string("module demo; //") +
                     static_cast<char>(static_cast<unsigned char>(255)));
    rejects<CompileError>([&] { compile_project(p); });
}
TEST(compiler_unsafe_paths_unknown_fields_and_depth)
{
    auto p = project("module demo;");
    auto &file = std::get<Json::Object>(
        std::get<Json::Array>(std::get<Json::Object>(p.value).at("files").value)[0].value);
    file.at("path") = Json(std::string("../escape.nfs"));
    rejects([&] { compile_project(p); });
    std::get<Json::Object>(p.value).emplace("unexpected", Json(true));
    rejects([&] { compile_project(p); });
    bad("module demo; fn x()->i64{return " + std::string(140, '(') + "1" + std::string(140, ')') +
            ";}",
        "limit");
}
TEST(compiler_string_tokens_cannot_be_grammar_or_operators)
{
    compile("module demo; const bang:string=\"!\"; const dash:string=\"-\"; const "
            "paren:string=\"(\"; fn punctuation()->string{return \";\";}");
}
TEST(compiler_session_identity_last_valid_and_thread_ownership)
{
    CompilerSession session;
    rejects([&] { session.snapshot(); });
    auto p = project("module demo; fn answer()->i64{return 42;}");
    CHECK(session.reload(to_json(p)));
    auto old = session.snapshot();
    auto key = old->at("cache_key").string();
    CHECK(old->at("source_files").array()[0].at("sha256").string() ==
          nf::resources::resource_digest(p.at("files").array()[0].at("source").string()));
    CHECK(session.generation() == 1 && session.reload(to_json(p)) && session.generation() == 1);
    CHECK(!session.reload(to_json(project("module demo; fn broken()->i64{return true;}"))));
    CHECK(session.snapshot() == old && session.generation() == 1 && !session.error().empty());
    CHECK(!session.reload(to_json(p) + std::string(1048577, ' ')));
    CHECK(session.snapshot() == old && session.generation() == 1);
    CHECK(
        session.reload(to_json(project("module demo; // comment\nfn answer()->i64{return 42;}"))));
    CHECK(session.generation() == 2 && session.snapshot()->at("cache_key").string() != key);
    CHECK(old->at("cache_key").string() == key);
    bool denied = false;
    std::thread wrong(
        [&]
        {
            try
            {
                session.generation();
            }
            catch (...)
            {
                denied = true;
            }
        });
    wrong.join();
    CHECK(denied);
}
TEST(compiler_rejects_string_type_tokens_and_unimported_symbols)
{
    bad("module demo; fn x()->\"i64\"{return 1;}", "type");
    bad("module demo; fn x()->i64{return unimported.call();}", "symbol");
    bad("module demo; const x:i64=1+2;", "constant");
}
TEST(compiler_project_format_uses_exact_numbers)
{
    for (const auto &number :
         {"1.000000000000000000000000000001", "0.999999999999999999999999999999"})
    {
        auto input = std::string("{\"format\":") + number +
                     ",\"files\":[{\"path\":\"main.nfs\",\"source\":\"module demo;\"}]}";
        rejects<CompileError>([&] { compile_project(parse_json_exact(input)); });
    }
    compile_project(parse_json_exact(
        "{\"format\":1e0,\"files\":[{\"path\":\"main.nfs\",\"source\":\"module demo;\"}]}"));
}
TEST(compiler_declarations_and_literals_have_source_locations)
{
    const std::string source =
        "module demo; // 夜\r\nconst seed:i64=21;\r\nfn twice(x:i64)->i64{return x+seed;}";
    auto ir = compile(source);
    const auto &map = ir.at("source_map");
    const auto &constant = ir.at("modules").array()[0].at("constants").at("seed");
    CHECK(constant.at("op").string() == "literal");
    const auto &literal_span = map.at(constant.at("id").string());
    CHECK(literal_span.at("start").string() == std::to_string(source.find("21")));
    CHECK(literal_span.at("end").string() == std::to_string(source.find("21") + 2));
    CHECK(literal_span.at("line").string() == "2");
    const auto &fn = function(ir);
    CHECK(map.at(fn.at("id").string()).at("start").string() ==
          std::to_string(source.find("fn twice")));
    const auto &parameter = fn.at("parameters").array()[0];
    CHECK(map.at(parameter.at("id").string()).at("start").string() ==
          std::to_string(source.find("x:i64")));
    CHECK(ir.at("source_map").object().size() == 7);
}
TEST(compiler_limits_and_late_failure_preserve_the_session)
{
    CompilerSession session;
    CHECK(session.reload(to_json(project("module demo; fn answer()->i64{return 42;}"))));
    const auto retained = session.snapshot();
    std::string expression = "1";
    for (int i = 0; i < 80; ++i)
        expression += "+1";
    const auto too_deep = "module demo; fn answer()->i64{return " + expression + ";}";
    bad(too_deep, "limit");
    CHECK(!session.reload(to_json(project(too_deep))));
    CHECK(session.snapshot() == retained && session.generation() == 1);
    bad("module demo; const text:string=\"" + std::string(16385, 'a') + "\";", "string");
    bad("module demo; const " + std::string(129, 'a') + ":i64=1;", "limit");
    std::string functions = "module demo;";
    for (int i = 0; i < 1025; ++i)
        functions += "fn f" + std::to_string(i) + "()->void{}";
    bad(functions, "limit");
    auto unknown = project("module demo;");
    std::get<Json::Object>(unknown.value).emplace("typo", Json(true));
    rejects<CompileError>([&] { compile_project(unknown); });
    auto &file = std::get<Json::Array>(std::get<Json::Object>(unknown.value).at("files").value)[0];
    std::get<Json::Object>(unknown.value).erase("typo");
    std::get<Json::Object>(file.value).emplace("typo", Json(true));
    rejects<CompileError>([&] { compile_project(unknown); });
}
TEST(compiler_project_diagnostics_are_bounded_utf8)
{
    auto input = project("module demo;");
    std::string key;
    for (int i = 0; i < 2000; ++i)
        key += "夜";
    std::get<Json::Object>(input.value).emplace(key, Json(true));
    try
    {
        compile_project(input);
        CHECK(false);
    }
    catch (const CompileError &error)
    {
        const auto &message = error.diagnostic().at("message").string();
        CHECK(message.size() <= 2048);
        CHECK(valid_utf8(message));
    }
}
int main() { return run_tests(); }
