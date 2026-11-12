#pragma once
#include "json.hpp"
#include <neonforge/image.hpp>

namespace nf::image
{
inline constexpr uint64_t max_contract_size = 65536;
enum class LookupKind
{
    name,
    ordinal,
    rva
};
enum class RequiredRegion
{
    code,
    read_only_data,
    writable_data
};
struct SymbolRequirement
{
    std::string id, name, sha256;
    LookupKind lookup{};
    RequiredRegion region{};
    uint32_t selector{}, expected_rva{}, length{};
};
class Contract
{
  public:
    const std::string &fingerprint() const noexcept { return fingerprint_; }

  private:
    Contract() = default;
    friend Contract parse_contract(std::string_view);
    friend Json verify_contract(const Contract &, std::span<const uint8_t>);
    std::string fingerprint_, image_sha256_;
    bool dll_{};
    std::vector<SymbolRequirement> symbols_;
};
Contract parse_contract(std::string_view text);
Json verify_contract(const Contract &contract, std::span<const uint8_t> bytes);
} // namespace nf::image
