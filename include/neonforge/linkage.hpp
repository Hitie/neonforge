#pragma once
#include <neonforge/image.hpp>

namespace nf::image
{
inline constexpr uint32_t max_import_modules = 4096, max_import_slots = 131072;
inline constexpr uint32_t max_relocations = 262144, max_relocation_blocks = 65536;
inline constexpr uint64_t max_linkage_metadata = 32ull * 1024 * 1024;

struct ImportModule
{
    std::string name;
    uint32_t lookup_rva{}, iat_rva{}, symbol_count{};
    bool lookup_from_iat{};
};
struct ImportSlot
{
    uint32_t rva{}, lookup_rva{}, module_index{};
    std::string name;
    uint16_t hint{}, ordinal{};
    bool by_ordinal{};
};
struct BaseRelocation
{
    uint32_t rva{};
    uint16_t type = 10;
    uint8_t width = 8;
};
class LinkageTable;
LinkageTable parse_linkage(std::span<const uint8_t> bytes);
// Owned static metadata; no dependency resolution or relocation execution.
class LinkageTable
{
  public:
    std::span<const ImportModule> modules() const noexcept { return modules_; }
    std::span<const ImportSlot> imports() const noexcept { return imports_; }
    std::span<const BaseRelocation> relocations() const noexcept { return relocations_; }
    const ImportSlot *import_at(uint32_t rva) const noexcept;
    const BaseRelocation *relocation_at(uint32_t rva) const noexcept;
    uint64_t metadata_bytes() const noexcept { return metadata_bytes_; }
    uint32_t relocation_blocks() const noexcept { return blocks_; }
    uint32_t absolute_padding() const noexcept { return padding_; }
    bool has_import_directory() const noexcept { return imports_present_; }
    bool has_relocation_directory() const noexcept { return relocs_present_; }
    bool has_iat_directory() const noexcept { return iat_present_; }

  private:
    LinkageTable() = default;
    friend LinkageTable parse_linkage(std::span<const uint8_t>);
    std::vector<ImportModule> modules_;
    std::vector<ImportSlot> imports_;
    std::vector<BaseRelocation> relocations_;
    uint64_t metadata_bytes_{};
    uint32_t blocks_{}, padding_{};
    bool imports_present_{}, relocs_present_{}, iat_present_{};
};
} // namespace nf::image
