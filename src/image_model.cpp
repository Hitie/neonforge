#include <algorithm>
#include <limits>
#include <neonforge/image.hpp>

namespace nf::image
{
namespace
{
constexpr uint32_t executable = 0x20000000, writable = 0x80000000, readable = 0x40000000;
constexpr uint64_t limit32 = uint64_t{1} << 32;
[[noreturn]] void fail(const char *reason) { throw Error(reason); }
uint64_t end(uint64_t at, uint64_t size)
{
    if (at >= limit32 || size > limit32 - at)
        fail("image_range_overflow");
    return at + size;
}
bool power2(uint32_t n) { return n && !(n & (n - 1)); }
uint64_t aligned(uint64_t value, uint32_t alignment)
{
    auto result = (value + alignment - 1) & ~(uint64_t{alignment} - 1);
    if (result >= limit32)
        fail("image_alignment_overflow");
    return result;
}
bool overlap(uint64_t a, uint64_t ae, uint64_t b, uint64_t be) { return a < be && b < ae; }
struct Reader
{
    std::span<const uint8_t> bytes;
    void require(uint64_t at, uint64_t size) const
    {
        if (at > bytes.size() || size > bytes.size() - at)
            fail("image_truncated");
    }
    uint16_t u16(uint64_t at) const
    {
        require(at, 2);
        return uint16_t(bytes[static_cast<size_t>(at)]) |
               (uint16_t(bytes[static_cast<size_t>(at + 1)]) << 8);
    }
    uint32_t u32(uint64_t at) const
    {
        require(at, 4);
        uint32_t result = 0;
        for (unsigned i = 0; i < 4; ++i)
            result |= uint32_t(bytes[static_cast<size_t>(at + i)]) << (8 * i);
        return result;
    }
};
} // namespace

Region Image::locate(uint32_t rva, uint32_t size) const
{
    if (!size || end(rva, size) > image_size_)
        fail("image_unmapped_span");
    if (rva < header_size_)
    {
        if (uint64_t{rva} + size > header_size_)
            fail("image_cross_region_span");
        return {rva, size, rva, RegionKind::headers, true, false, false};
    }
    for (const auto &s : sections_)
    {
        const auto virtual_size = s.virtual_size ? s.virtual_size : s.raw_size;
        if (rva < s.rva || uint64_t{rva} >= uint64_t{s.rva} + virtual_size)
            continue;
        auto offset = rva - s.rva;
        if (uint64_t{offset} + size > virtual_size)
            fail("image_cross_region_span");
        Region result{rva,
                      size,
                      {},
                      RegionKind::zero_fill,
                      bool(s.characteristics & readable),
                      bool(s.characteristics & writable),
                      bool(s.characteristics & executable)};
        if (uint64_t{offset} + size <= s.raw_size)
        {
            result.file_offset = s.raw_offset + offset;
            result.kind = result.executable ? RegionKind::code : RegionKind::data;
        }
        else if (offset < s.raw_size)
            result.kind = RegionKind::mixed;
        return result;
    }
    fail("image_unmapped_span");
}
Region Image::code_span(uint32_t rva, uint32_t size) const
{
    auto result = locate(rva, size);
    if (!result.file_offset || result.kind != RegionKind::code || result.writable)
        fail("image_not_immutable_code");
    return result;
}
const Export *Image::named(std::string_view name) const noexcept
{
    auto found = std::lower_bound(names_.begin(), names_.end(), name,
                                  [](const Name &a, std::string_view b) { return a.name < b; });
    if (found == names_.end() || found->name != name)
        return nullptr;
    auto &result = exports_[found->index];
    return result.rva ? &result : nullptr;
}
const Export *Image::ordinal(uint32_t number) const noexcept
{
    if (exports_.empty() || number < exports_.front().ordinal)
        return nullptr;
    auto index = uint64_t{number} - exports_.front().ordinal;
    if (index >= exports_.size() || !exports_[static_cast<size_t>(index)].rva)
        return nullptr;
    return &exports_[static_cast<size_t>(index)];
}

Image parse(std::span<const uint8_t> bytes)
{
    if (bytes.size() > max_file_size)
        fail("image_file_limit");
    Reader in{bytes};
    if (in.u16(0) != 0x5a4d)
        fail("image_dos_header");
    const uint64_t pe = in.u32(60);
    if (pe < 64 || in.u32(pe) != 0x4550)
        fail("image_pe_header");
    if (in.u16(pe + 4) != 0x8664)
        fail("image_not_amd64");
    auto count = in.u16(pe + 6), optional_size = in.u16(pe + 20);
    auto characteristics = in.u16(pe + 22);
    if (!count || count > 96 || !(characteristics & 2))
        fail("image_file_header");
    const uint64_t opt = pe + 24;
    in.require(opt, optional_size);
    if (optional_size < 112 || in.u16(opt) != 0x20b)
        fail("image_not_pe32_plus");
    auto section_alignment = in.u32(opt + 32), file_alignment = in.u32(opt + 36);
    if (!power2(section_alignment) || !power2(file_alignment) ||
        section_alignment < file_alignment ||
        (section_alignment < 4096 ? section_alignment != file_alignment
                                  : (file_alignment < 512 || file_alignment > 65536)))
        fail("image_invalid_alignment");
    Image result;
    result.dll_ = bool(characteristics & 0x2000);
    result.image_size_ = in.u32(opt + 56);
    result.header_size_ = in.u32(opt + 60);
    const uint64_t table = opt + optional_size, table_size = uint64_t{count} * 40;
    in.require(table, table_size);
    if (!result.image_size_ || result.image_size_ % section_alignment || !result.header_size_ ||
        result.header_size_ % file_alignment || table + table_size > result.header_size_ ||
        result.header_size_ > result.image_size_)
        fail("image_invalid_sizes");
    in.require(0, result.header_size_);
    auto directory_count = in.u32(opt + 108);
    if (directory_count > 16 || uint64_t{112} + directory_count * 8 > optional_size)
        fail("image_directory_bounds");
    for (unsigned i = 0; i < count; ++i)
    {
        auto at = table + i * 40;
        Section s{in.u32(at + 12), in.u32(at + 8), in.u32(at + 16), in.u32(at + 20),
                  in.u32(at + 36)};
        const auto extent = std::max(s.virtual_size, s.raw_size);
        if (!extent || s.rva % section_alignment ||
            s.rva < aligned(result.header_size_, section_alignment) ||
            aligned(end(s.rva, extent), section_alignment) > result.image_size_)
            fail("image_section_virtual_range");
        if (s.raw_size)
        {
            if (s.raw_offset < result.header_size_ || s.raw_offset % file_alignment ||
                s.raw_size % file_alignment)
                fail("image_section_raw_alignment");
            in.require(s.raw_offset, s.raw_size);
            (void)end(s.raw_offset, s.raw_size);
            if (section_alignment < 4096 && s.raw_offset != s.rva)
                fail("image_low_alignment_layout");
        }
        for (const auto &previous : result.sections_)
        {
            if (overlap(
                    s.rva, aligned(end(s.rva, extent), section_alignment), previous.rva,
                    aligned(end(previous.rva, std::max(previous.virtual_size, previous.raw_size)),
                            section_alignment)))
                fail("image_section_virtual_overlap");
            if (s.raw_size && previous.raw_size &&
                overlap(s.raw_offset, end(s.raw_offset, s.raw_size), previous.raw_offset,
                        end(previous.raw_offset, previous.raw_size)))
                fail("image_section_raw_overlap");
        }
        result.sections_.push_back(s);
    }
    if (!directory_count)
        return result;
    auto export_rva = in.u32(opt + 112), export_size = in.u32(opt + 116);
    if (!export_rva && !export_size)
        return result;
    if (!export_rva || export_size < 40)
        fail("image_export_directory");
    const auto export_end = end(export_rva, export_size);
    auto file_at = [&](uint32_t rva, uint32_t size) -> uint32_t
    {
        auto region = result.locate(rva, size);
        if (!region.file_offset)
            fail("image_export_not_file_backed");
        return *region.file_offset;
    };
    const auto dir = file_at(export_rva, export_size);
    if (in.u32(dir))
        fail("image_export_flags");
    auto base = in.u32(dir + 16), functions = in.u32(dir + 20), names = in.u32(dir + 24);
    if (functions > 65536 || names > 65536 || (names && !functions) ||
        (functions && uint64_t{base} + functions - 1 >= limit32))
        fail("image_export_limit");
    size_t string_bytes = 0;
    auto string_at = [&](uint32_t rva, uint64_t bound) -> std::string
    {
        std::string value;
        for (uint32_t n = 0; n <= 512; ++n)
        {
            auto current = uint64_t{rva} + n;
            if (current >= bound || current >= limit32)
                fail("image_export_string_bounds");
            auto pos = file_at(static_cast<uint32_t>(current), 1);
            const auto c = bytes[pos];
            if (++string_bytes > 4 * 1024 * 1024)
                fail("image_export_string_limit");
            if (!c)
            {
                if (value.empty())
                    fail("image_export_empty_string");
                (void)file_at(rva, n + 1);
                return value;
            }
            if (c < 0x20 || c > 0x7e || n == 512)
                fail("image_export_string_encoding");
            value.push_back(static_cast<char>(c));
        }
        fail("image_export_string_limit");
    };
    (void)string_at(in.u32(dir + 12), limit32);
    struct Table
    {
        uint32_t rva, size, offset;
    };
    std::vector<Table> tables{{export_rva, 40, dir}};
    auto read_table = [&](uint32_t rva, uint32_t size) -> uint32_t
    {
        if (!size)
            return 0;
        if (!rva)
            fail("image_export_table_null");
        const auto offset = file_at(rva, size);
        for (const auto &t : tables)
            if (overlap(rva, end(rva, size), t.rva, end(t.rva, t.size)))
                fail("image_export_table_overlap");
        tables.push_back({rva, size, offset});
        return offset;
    };
    auto address_table = read_table(in.u32(dir + 28), functions * 4);
    auto name_table = read_table(in.u32(dir + 32), names * 4);
    auto ordinal_table = read_table(in.u32(dir + 36), names * 2);
    for (uint32_t i = 0; i < functions; ++i)
    {
        Export symbol{base + i, in.u32(address_table + i * 4), {}};
        if (symbol.rva)
        {
            if (symbol.rva >= export_rva && symbol.rva < export_end)
            {
                symbol.forwarder = string_at(symbol.rva, export_end);
                const auto dot = symbol.forwarder.find_last_of('.');
                if (dot == std::string::npos || !dot || dot + 1 == symbol.forwarder.size())
                    fail("image_invalid_forwarder");
                if (symbol.forwarder[dot + 1] == '#')
                {
                    if (dot + 2 == symbol.forwarder.size())
                        fail("image_invalid_forwarder");
                    uint64_t ordinal = 0;
                    for (size_t j = dot + 2; j < symbol.forwarder.size(); ++j)
                    {
                        const auto c = symbol.forwarder[j];
                        if (c < '0' || c > '9')
                            fail("image_invalid_forwarder");
                        ordinal = ordinal * 10 + (c - '0');
                        if (ordinal > 65535)
                            fail("image_invalid_forwarder");
                    }
                }
            }
            else
                (void)result.locate(symbol.rva, 1);
        }
        result.exports_.push_back(std::move(symbol));
    }
    for (uint32_t i = 0; i < names; ++i)
    {
        auto index = in.u16(ordinal_table + i * 2);
        if (index >= functions || !result.exports_[index].rva)
            fail("image_export_ordinal");
        auto name = string_at(in.u32(name_table + i * 4), limit32);
        if (!result.names_.empty() && result.names_.back().name >= name)
            fail("image_export_name_order");
        result.names_.push_back({std::move(name), index});
    }
    return result;
}
} // namespace nf::image
