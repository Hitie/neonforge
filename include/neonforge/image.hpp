#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace nf::image
{
inline constexpr uint64_t max_file_size = 512ull * 1024 * 1024;
class Error : public std::runtime_error
{
  public:
    explicit Error(const char *reason) : std::runtime_error(reason) {}
};
enum class RegionKind
{
    headers,
    code,
    data,
    zero_fill,
    mixed
};
struct Region
{
    uint32_t rva{}, size{};
    std::optional<uint32_t> file_offset;
    RegionKind kind{};
    bool readable{}, writable{}, executable{};
};
struct Section
{
    uint32_t rva{}, virtual_size{}, raw_size{}, raw_offset{}, characteristics{};
};
struct Export
{
    uint32_t ordinal{}, rva{};
    std::string forwarder;
};
class Image;
Image parse(std::span<const uint8_t> bytes);

// Owned metadata only. No member is a callable address or a pointer into the input.
class Image
{
  public:
    std::span<const Section> sections() const noexcept { return sections_; }
    std::span<const Export> exports() const noexcept { return exports_; }
    size_t named_count() const noexcept { return names_.size(); }
    bool is_dll() const noexcept { return dll_; }
    uint32_t image_size() const noexcept { return image_size_; }
    uint32_t header_size() const noexcept { return header_size_; }
    Region locate(uint32_t rva, uint32_t size) const;
    Region code_span(uint32_t rva, uint32_t size) const;
    const Export *named(std::string_view name) const noexcept;
    const Export *ordinal(uint32_t number) const noexcept;

  private:
    struct Name
    {
        std::string name;
        uint32_t index;
    };
    Image() = default;
    friend Image parse(std::span<const uint8_t>);
    bool dll_{};
    uint32_t image_size_{}, header_size_{};
    std::vector<Section> sections_;
    std::vector<Export> exports_;
    std::vector<Name> names_;
};
} // namespace nf::image
