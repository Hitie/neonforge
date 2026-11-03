#include "compiler_internal.hpp"
namespace nf::compiler
{
void CompilerSession::check() const
{
    if (thread_ != std::this_thread::get_id())
        throw std::logic_error("compiler session requires its creating thread");
}
bool CompilerSession::reload(std::string_view source) { return reload_input(source, false); }
bool CompilerSession::reload_artifact(std::string_view source)
{
    return reload_input(source, true);
}
bool CompilerSession::reload_input(std::string_view source, bool artifact)
{
    check();
    try
    {
        auto candidate = std::make_shared<const Json>(
            artifact ? load_artifact(source).at("ir") : compile_project(parse_json_exact(source)));
        if (!plan_ || plan_->at("cache_key").string() != candidate->at("cache_key").string())
        {
            if (generation_ == UINT64_MAX)
                throw std::logic_error("compiler generation exhausted");
            plan_ = std::move(candidate);
            ++generation_;
        }
        error_.clear();
        return true;
    }
    catch (const CompileError &e)
    {
        error_ = to_json(e.diagnostic());
    }
    catch (const ParseError &e)
    {
        error_ = "compiler project JSON at byte " + std::to_string(e.offset) + ": " + e.what();
    }
    catch (const std::exception &e)
    {
        error_ = e.what();
    }
    if (error_.size() > 4096)
        error_.resize(4096);
    while (!valid_utf8(error_))
        error_.pop_back();
    return false;
}
std::shared_ptr<const Json> CompilerSession::snapshot() const
{
    check();
    if (!plan_)
        throw std::logic_error("compiler session has no valid plan");
    return plan_;
}
uint64_t CompilerSession::generation() const
{
    check();
    return generation_;
}
std::string_view CompilerSession::error() const
{
    check();
    return error_;
}
} // namespace nf::compiler
