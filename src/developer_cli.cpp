#include "developer_model.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace
{
nf::Json error()
{
    return nf::Json(nf::Json::Object{
        {"ok", nf::Json(false)}, {"error", nf::Json(std::string("invalid or unsupported input"))}});
}
template <class Char> int run(int argc, Char **argv)
{
    if (argc != 3)
    {
        std::cerr << "nf_console check|describe|run|preview <project.json>\n";
        return 2;
    }
    std::string mode;
    for (auto p = argv[1]; *p; ++p)
    {
        if (*p > 127 || *p < 0)
            return 2;
        mode.push_back(static_cast<char>(*p));
    }
    if (mode != "check" && mode != "describe" && mode != "run" && mode != "preview")
        return 2;
    try
    {
#ifdef _WIN32
        if (_setmode(_fileno(stdout), _O_BINARY) == -1 || _setmode(_fileno(stdin), _O_BINARY) == -1)
            throw std::runtime_error("stream unavailable");
#endif
        std::ifstream input(std::filesystem::path(argv[2]), std::ios::binary);
        if (!input)
            throw std::runtime_error("project unavailable");
        std::string source(nf::developer::project_bytes + 1, '\0');
        input.read(source.data(), static_cast<std::streamsize>(source.size()));
        source.resize(static_cast<size_t>(input.gcount()));
        if (input.bad())
            throw std::runtime_error("project read failed");
        nf::developer::Console console(
            nf::parse_json_exact_limited(source, nf::developer::project_bytes, 16384));
        bool failed = false;
        if (mode == "check")
            std::cout << "{\"valid\":true,\"game_tested\":false}\n";
        else if (mode == "describe")
            std::cout << nf::to_json(console.describe()) << '\n';
        else if (mode == "preview")
            std::cout << nf::developer::preview_html(console.describe());
        else
        {
            size_t lines = 0;
            for (;;)
            {
                std::string line;
                bool any = false, over = false;
                char c = 0;
                while (std::cin.get(c))
                {
                    any = true;
                    if (c == '\n')
                        break;
                    if (line.size() < nf::developer::command_bytes)
                        line += c;
                    else
                        over = true;
                }
                if (std::cin.bad())
                    throw std::runtime_error("command read failed");
                if (!any)
                    break;
                if (++lines > 4096)
                {
                    std::cout << nf::to_json(error()) << '\n';
                    failed = true;
                    break;
                }
                try
                {
                    if (over)
                        throw std::invalid_argument("command limit");
                    auto result = console.execute(
                        nf::parse_json_exact_limited(line, nf::developer::command_bytes, 4096));
                    std::cout << nf::to_json(nf::Json(nf::Json::Object{
                                     {"ok", nf::Json(true)}, {"result", std::move(result)}}))
                              << '\n';
                }
                catch (...)
                {
                    std::cout << nf::to_json(error()) << '\n';
                    failed = true;
                }
                std::cout.flush();
                if (!std::cout)
                    throw std::runtime_error("output failed");
            }
        }
        std::cout.flush();
        return std::cout ? (failed ? 1 : 0) : 3;
    }
    catch (...)
    {
        std::cerr << nf::to_json(error()) << '\n';
        return std::cout ? 1 : 3;
    }
}
} // namespace
#ifdef _WIN32
int wmain(int argc, wchar_t **argv) { return run(argc, argv); }
#else
int main(int argc, char **argv) { return run(argc, argv); }
#endif
