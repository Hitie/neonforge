#pragma once
#include <neonforge/image.hpp>

namespace nf::image
{
inline constexpr uint32_t max_runtime_functions = 131072;
inline constexpr uint64_t max_unwind_metadata = 32ull * 1024 * 1024;
inline constexpr uint32_t max_unwind_chain_depth = 64;

struct UnwindFunction
{
    uint32_t begin_rva{}, end_rva{}, unwind_rva{};
    uint32_t primary_begin_rva{}, primary_end_rva{}, primary_unwind_rva{}, handler_rva{};
    uint16_t operation_count{};
    uint8_t version{}, flags{}, primary_flags{}, prolog_size{}, code_slots{};
    uint8_t frame_register{}, frame_offset_bytes{}, chain_depth{};
};
class UnwindTable;
UnwindTable parse_unwind(std::span<const uint8_t> bytes);

// Declared static ranges only; no input pointers, stack unwinding or callable addresses.
class UnwindTable
{
  public:
    std::span<const UnwindFunction> functions() const noexcept { return functions_; }
    size_t unwind_info_count() const noexcept { return info_count_; }
    uint64_t metadata_bytes() const noexcept { return metadata_bytes_; }
    const UnwindFunction *function_at(uint32_t rva) const noexcept;

  private:
    UnwindTable() = default;
    friend UnwindTable parse_unwind(std::span<const uint8_t>);
    std::vector<UnwindFunction> functions_;
    size_t info_count_{};
    uint64_t metadata_bytes_{};
};
} // namespace nf::image
