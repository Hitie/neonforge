#include "compiler.hpp"
#include "data_model.hpp"
#include "developer_model.hpp"
#include "resource_model.hpp"
#include "test.hpp"
#include <array>
#include <charconv>
#include <random>

using namespace nf;
size_t iterations = 512;
uint64_t seed = 0x4e465143;

std::vector<std::string> corpus(std::string original)
{
    std::vector<std::string> out{original,
                                 "",
                                 "null",
                                 "[]",
                                 "{}",
                                 "{\"format\":true}",
                                 "{\"format\":1,\"format\":1}",
                                 std::string(1048577, ' '),
                                 std::string(70, '[') + "0" + std::string(70, ']'),
                                 "\"\\ud800\"",
                                 "[1e999]",
                                 "\"\xc0\x80\""};
    for (size_t i = 0; i < original.size(); ++i)
    {
        auto value = original;
        value.erase(i, 1);
        out.push_back(std::move(value));
    }
    std::mt19937_64 random(seed);
    constexpr std::array<unsigned char, 12> bytes{0,   1,   31,   '"',  '\\', '[',
                                                  '}', ':', 0x80, 0xc0, 0xff, '9'};
    for (size_t n = 0; n < iterations; ++n)
    {
        auto value = original;
        auto offset = static_cast<size_t>(random() % (value.size() + 1));
        switch (n % 5)
        {
        case 0:
            value.insert(offset, 1, static_cast<char>(bytes[random() % bytes.size()]));
            break;
        case 1:
            if (offset < value.size())
                value[offset] = static_cast<char>(random() & 255);
            break;
        case 2:
            value.resize(offset);
            break;
        case 3:
            value.insert(offset, value.substr(offset, std::min<size_t>(32, value.size() - offset)));
            break;
        case 4:
            if (offset < value.size())
                value.erase(offset, std::min<size_t>(8, value.size() - offset));
            break;
        }
        out.push_back(std::move(value));
    }
    return out;
}

const std::string data_source =
    R"({"format":1,"schemas":{"Item":{"fields":{"count":{"type":"i64"}}}},"transactions":[{"owner":"example.base","operations":[{"op":"create","record":"Items.Base","type":"Item"},{"op":"set","record":"Items.Base","field":"count","value":{"type":"i64","value":"42"}}]}]})";
const std::string resource_source =
    R"({"format":1,"locale":"en-us","fallback_locale":"en-us","types":{"Visual":{"fields":{"label":{"type":"string"}}}},"packages":[{"id":"example.base","version":"1.0.0","resources":{"original/mesh.nf":{"type":"Visual","fields":{"label":{"type":"string","value":"Original"}}}}}]})";
const std::string compiler_source =
    R"({"format":1,"files":[{"path":"src/main.nfs","source":"module example; fn value(x:i64)->i64 { if (x > 0) { return x + 1; } else { return 0; } }"}]})";

template <class Session, class Reload>
void retained_reload(Session &session, const std::string &original, Reload reload)
{
    CHECK(reload(original));
    size_t accepted = 0, rejected = 0;
    for (const auto &input : corpus(original))
    {
        auto previous = session.snapshot();
        auto generation = session.generation();
        bool ok = reload(input);
        if (!ok)
        {
            ++rejected;
            CHECK(session.snapshot() == previous && session.generation() == generation);
            CHECK(!session.error().empty() && session.error().size() <= 4096 &&
                  valid_utf8(session.error()));
        }
        else
        {
            ++accepted;
            auto current = session.snapshot();
            auto next = session.generation();
            CHECK(next == generation || next == generation + 1);
            CHECK(session.error().empty());
            CHECK(reload(input) && session.snapshot() == current && session.generation() == next);
            auto canonical = to_json(*current);
            CHECK(to_json(parse_json_exact_limited(canonical, 32 * 1048576, 1048576)) == canonical);
        }
    }
    CHECK(accepted && rejected);
}

TEST(malformed_resource_reload_retains_last_valid_snapshot)
{
    resources::ResourceSession session;
    retained_reload(session, resource_source,
                    [&](const auto &input) { return session.reload(input); });
}
TEST(malformed_compiler_reload_retains_last_valid_snapshot)
{
    compiler::CompilerSession session;
    retained_reload(session, compiler_source,
                    [&](const auto &input) { return session.reload(input); });
}
TEST(malformed_compiler_artifacts_retain_last_valid_snapshot)
{
    compiler::CompilerSession session;
    auto artifact = to_json(compiler::make_artifact(compiler_source));
    retained_reload(session, artifact,
                    [&](const auto &input) { return session.reload_artifact(input); });
}
TEST(mutated_source_reaches_compiler_lexer_and_type_checks)
{
    compiler::CompilerSession session;
    const std::string original =
        "module example; fn value(x:i64)->i64 { if (x > 0) { return x + 1; } else { return 0; } }";
    auto project = [](const std::string &input)
    {
        return to_json(Json(Json::Object{{"format", Json(1.0)},
                                         {"files", Json(Json::Array{Json(Json::Object{
                                                       {"path", Json(std::string("src/main.nfs"))},
                                                       {"source", Json(input)}})})}}));
    };
    CHECK(session.reload(project(original)));
    size_t rejected = 0;
    for (const auto &input : corpus(original))
    {
        if (!valid_utf8(input))
            continue;
        auto previous = session.snapshot();
        auto generation = session.generation();
        if (!session.reload(project(input)))
        {
            ++rejected;
            CHECK(session.snapshot() == previous && session.generation() == generation);
            CHECK(!session.error().empty() && valid_utf8(session.error()) &&
                  session.error().size() <= 4096);
        }
        else
        {
            auto current = session.snapshot();
            auto next = session.generation();
            CHECK(session.reload(project(input)) && session.snapshot() == current &&
                  session.generation() == next);
        }
    }
    CHECK(rejected);
}
TEST(malformed_data_reload_and_checkpoint_retain_last_valid_state)
{
    data::ProjectSession session;
    CHECK(session.reload(data_source));
    size_t accepted = 0, rejected = 0;
    for (const auto &input : corpus(data_source))
    {
        auto previous = to_json(session.checkpoint());
        auto generation = session.generation();
        if (!session.reload(input))
        {
            ++rejected;
            CHECK(to_json(session.checkpoint()) == previous && session.generation() == generation);
            CHECK(!session.error().empty() && session.error().size() <= 4096 &&
                  valid_utf8(session.error()));
        }
        else
        {
            ++accepted;
            auto current = to_json(session.checkpoint());
            auto next = session.generation();
            CHECK(next == generation || next == generation + 1);
            CHECK(session.reload(input) && session.generation() == next && session.error().empty());
            CHECK(session.restore(current) && session.generation() == next);
            data::ProjectSession copy;
            CHECK(copy.restore(current) && to_json(copy.checkpoint()) == current);
        }
    }
    CHECK(accepted && rejected);
    CHECK(session.reload(data_source));
    for (const auto &input : corpus(to_json(session.checkpoint())))
    {
        auto previous = to_json(session.checkpoint());
        auto generation = session.generation();
        if (!session.restore(input))
        {
            CHECK(to_json(session.checkpoint()) == previous && session.generation() == generation);
            CHECK(!session.error().empty() && valid_utf8(session.error()) &&
                  session.error().size() <= 4096);
        }
        else
        {
            auto current = to_json(session.checkpoint());
            auto next = session.generation();
            CHECK(session.restore(input) && session.generation() == next &&
                  to_json(session.checkpoint()) == current);
        }
    }
}
TEST(malformed_console_commands_preserve_visible_state)
{
    developer::Console console(parse_json_exact(
        R"({"format":1,"title":"Original controls","settings":[{"id":"example.count","label":"Count","type":"integer","default":8,"min":1,"max":16}],"actions":[]})"));
    size_t accepted = 0, rejected = 0;
    for (const auto &input : corpus(R"({"op":"set","id":"example.count","value":12})"))
    {
        auto previous = to_json(console.describe());
        bool ok = false;
        try
        {
            console.execute(parse_json_exact(input));
            ok = true;
        }
        catch (const std::exception &)
        {
        }
        if (ok)
            ++accepted;
        else
        {
            ++rejected;
            CHECK(to_json(console.describe()) == previous);
        }
    }
    CHECK(accepted && rejected);
}

int main(int argc, char **argv)
{
    if (argc > 3)
        return 2;
    if (argc > 1)
    {
        std::string_view count(argv[1]);
        auto result = std::from_chars(count.data(), count.data() + count.size(), iterations);
        if (result.ec != std::errc{} || result.ptr != count.data() + count.size() ||
            iterations < 1 || iterations > 100000)
            return 2;
    }
    if (argc > 2)
    {
        std::string_view value(argv[2]);
        auto result = std::from_chars(value.data(), value.data() + value.size(), seed);
        if (result.ec != std::errc{} || result.ptr != value.data() + value.size())
            return 2;
    }
    std::cout << "Mutation seed " << seed << ", random cases per model " << iterations << '\n';
    return run_tests();
}
