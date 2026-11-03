#include "compiler.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace
{
constexpr size_t input_limit = 1048576;
std::string bounded(std::string value)
{
    if (value.size() > 4096)
        value.resize(4096);
    while (!nf::valid_utf8(value))
        value.pop_back();
    return value;
}
void failure(std::string code, std::string message)
{
    std::cerr << nf::to_json(
                     nf::Json(nf::Json::Object{{"code", nf::Json(std::move(code))},
                                               {"message", nf::Json(bounded(std::move(message)))},
                                               {"span", nf::Json(nullptr)}}))
              << '\n';
}
template <class Text> int run(int argc, Text **argv)
{
    using View = std::basic_string_view<Text>;
    auto text = [](const char *value)
    {
        std::basic_string<Text> result;
        for (; *value; ++value)
            result.push_back(static_cast<Text>(*value));
        return result;
    };
    if (argc != 3 || (View(argv[1]) != text("compile") && View(argv[1]) != text("check")))
    {
        std::cerr
            << "NEONFORGE offline compiler\n  nf_compiler compile|check <project.json or ->\n";
        return 2;
    }
    try
    {
        bool streamed = View(argv[2]) == text("-");
#ifdef _WIN32
        if (_setmode(_fileno(stdout), _O_BINARY) == -1 ||
            (streamed && _setmode(_fileno(stdin), _O_BINARY) == -1))
            throw std::runtime_error("cannot configure binary compiler streams");
#endif
        std::ifstream file;
        if (!streamed)
            file.open(std::filesystem::path(argv[2]), std::ios::binary);
        auto &input = streamed ? std::cin : static_cast<std::istream &>(file);
        if (!input)
            throw std::runtime_error("cannot read compiler project");
        std::string source(input_limit + 1, '\0');
        input.read(source.data(), static_cast<std::streamsize>(source.size()));
        source.resize(static_cast<size_t>(input.gcount()));
        if (input.bad())
            throw std::runtime_error("compiler project read failure");
        if (source.size() > input_limit)
        {
            failure("limit", "compiler project exceeds 1 MiB");
            return 1;
        }
        auto result = nf::compiler::compile_project(nf::parse_json_exact(source));
        if (View(argv[1]) == text("check"))
            result = nf::Json(nf::Json::Object{
                {"valid", nf::Json(true)},
                {"cache_key", result.at("cache_key")},
                {"modules", nf::Json(std::to_string(result.at("modules").array().size()))},
                {"engine_adapter_ready", nf::Json(false)},
                {"game_tested", nf::Json(false)}});
        std::cout << nf::to_json(result) << '\n';
        std::cout.flush();
        if (!std::cout)
            throw std::runtime_error("compiler output failed");
        return 0;
    }
    catch (const nf::compiler::CompileError &e)
    {
        std::cerr << nf::to_json(e.diagnostic()) << '\n';
        return 1;
    }
    catch (const nf::ParseError &e)
    {
        failure("json", "byte " + std::to_string(e.offset) + ": " + e.what());
        return 1;
    }
    catch (const std::exception &e)
    {
        failure("system", e.what());
        return 3;
    }
}
} // namespace
#ifdef _WIN32
int wmain(int argc, wchar_t **argv) { return run(argc, argv); }
#else
int main(int argc, char **argv) { return run(argc, argv); }
#endif
