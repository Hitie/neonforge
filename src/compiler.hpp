#pragma once
#include "json.hpp"
#include <cstdint>
#include <thread>
namespace nf::compiler
{
class CompileError : public std::logic_error
{
    Json diagnostic_;

  public:
    explicit CompileError(Json diagnostic);
    const Json &diagnostic() const { return diagnostic_; }
};
Json compile_project(const Json &project);
class CompilerSession
{
    std::thread::id thread_ = std::this_thread::get_id();
    std::shared_ptr<const Json> plan_;
    uint64_t generation_ = 0;
    std::string error_;
    void check() const;

  public:
    CompilerSession() = default;
    CompilerSession(const CompilerSession &) = delete;
    CompilerSession &operator=(const CompilerSession &) = delete;
    bool reload(std::string_view);
    std::shared_ptr<const Json> snapshot() const;
    uint64_t generation() const;
    std::string_view error() const;
};
} // namespace nf::compiler
