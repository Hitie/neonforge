#pragma once
#include "json.hpp"
#include <cstdint>
#include <thread>
namespace nf::compiler
{
inline constexpr std::string_view compiler_version = "0.1.9-dev.2";
inline constexpr size_t artifact_byte_limit = 20 * 1048576;
class CompileError : public std::logic_error
{
    Json diagnostic_;

  public:
    explicit CompileError(Json diagnostic);
    const Json &diagnostic() const { return diagnostic_; }
};
Json compile_project(const Json &project);
Json make_artifact(std::string_view project_json);
Json load_artifact(std::string_view artifact_json);
class CompilerSession
{
    std::thread::id thread_ = std::this_thread::get_id();
    std::shared_ptr<const Json> plan_;
    uint64_t generation_ = 0;
    std::string error_;
    void check() const;
    bool reload_input(std::string_view, bool artifact);

  public:
    CompilerSession() = default;
    CompilerSession(const CompilerSession &) = delete;
    CompilerSession &operator=(const CompilerSession &) = delete;
    bool reload(std::string_view);
    bool reload_artifact(std::string_view);
    std::shared_ptr<const Json> snapshot() const;
    uint64_t generation() const;
    std::string_view error() const;
};
} // namespace nf::compiler
