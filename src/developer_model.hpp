#pragma once
#include "json.hpp"
#include <set>
#include <thread>

namespace nf::developer
{
inline constexpr size_t project_bytes = 1048576, command_bytes = 16384;
std::string canonical_chord(std::string_view);
class Console
{
    std::thread::id thread_ = std::this_thread::get_id();
    std::string title_;
    Json::Object settings_, actions_, values_, bindings_;
    std::set<std::string> held_;
    bool focused_ = true, menu_ = false;
    void check() const;
    void validate_bindings(const Json::Object &) const;
    Json snapshot() const;

  public:
    explicit Console(const Json &project);
    Console(const Console &) = delete;
    Console &operator=(const Console &) = delete;
    Json execute(const Json &command);
    Json describe() const;
};
std::string preview_html(const Json &description);
} // namespace nf::developer
