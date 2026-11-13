#include "image_bytes.hpp"
#include <algorithm>
#include <map>
#include <neonforge/linkage.hpp>
#include <set>

namespace nf::image
{
namespace
{
[[noreturn]] void fail(const char *reason) { throw Error(reason); }
uint32_t add(uint32_t rva, uint64_t offset)
{
    if (offset > UINT32_MAX - uint64_t{rva})
        fail("linkage_range_overflow");
    return rva + static_cast<uint32_t>(offset);
}
struct Directory
{
    uint32_t rva{}, size{};
};
struct Hint
{
    std::string name;
    uint16_t hint{};
};
struct Inspector
{
    const Image &image;
    detail::Reader in;
    uint64_t bytes = 0, strings = 0;
    std::map<uint32_t, uint64_t> ranges;
    std::map<uint32_t, Hint> hints;
    uint32_t data(uint32_t rva, uint32_t size) const
    {
        const auto span = image.locate(rva, size);
        if (!span.file_offset || span.kind != RegionKind::data || !span.readable || span.executable)
            fail("linkage_metadata_region");
        return *span.file_offset;
    }
    void reserve(uint32_t rva, uint32_t size)
    {
        const auto end = uint64_t{rva} + size;
        const auto next = ranges.lower_bound(rva);
        if ((next != ranges.end() && next->first < end) ||
            (next != ranges.begin() && std::prev(next)->second > rva))
            fail("linkage_metadata_overlap");
        if (size > max_linkage_metadata - bytes)
            fail("linkage_metadata_limit");
        ranges.emplace(rva, end);
        bytes += size;
    }
    void string_budget(size_t size)
    {
        if (size > 4 * 1024 * 1024 - strings)
            fail("linkage_string_limit");
        strings += size;
    }
    std::string string(uint32_t rva, uint32_t limit)
    {
        if (!rva)
            fail("linkage_string");
        std::string result;
        for (uint32_t i = 0; i <= limit; ++i)
        {
            const auto byte = in.u8(data(add(rva, i), 1));
            if (!byte)
            {
                if (result.empty())
                    fail("linkage_string");
                (void)data(rva, i + 1);
                string_budget(i + 1);
                return result;
            }
            if (i == limit || byte < 0x20 || byte > 0x7e)
                fail("linkage_string");
            result += static_cast<char>(byte);
        }
        fail("linkage_string_limit");
    }
    const Hint &hint(uint32_t rva)
    {
        if (const auto found = hints.find(rva); found != hints.end())
            return found->second;
        if (rva % 2)
            fail("linkage_hint_alignment");
        Hint value;
        value.hint = in.u16(data(rva, 2));
        value.name = string(add(rva, 2), 512);
        const auto size = static_cast<uint32_t>(value.name.size() + 3);
        (void)data(rva, size);
        reserve(rva, size);
        return hints.emplace(rva, std::move(value)).first->second;
    }
};
std::string module_key(std::string_view name)
{
    std::string key;
    for (auto c : name)
    {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '.' || c == '_' || c == '-'))
            fail("linkage_module_name");
        key += c >= 'A' && c <= 'Z' ? static_cast<char>(c + 'a' - 'A') : c;
    }
    if (key.empty() || key.front() == '.' || key.back() == '.')
        fail("linkage_module_name");
    const auto stem = key.substr(0, key.find('.'));
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
        (stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) &&
         stem[3] >= '1' && stem[3] <= '9'))
        fail("linkage_module_name");
    return key;
}
template <class T> const T *covering(const std::vector<T> &values, uint32_t rva) noexcept
{
    auto found = std::upper_bound(values.begin(), values.end(), rva,
                                  [](uint32_t at, const T &value) { return at < value.rva; });
    if (found == values.begin())
        return nullptr;
    --found;
    return uint64_t{rva} < uint64_t{found->rva} + 8 ? &*found : nullptr;
}
} // namespace

const ImportSlot *LinkageTable::import_at(uint32_t rva) const noexcept
{
    return covering(imports_, rva);
}
const BaseRelocation *LinkageTable::relocation_at(uint32_t rva) const noexcept
{
    return covering(relocations_, rva);
}

LinkageTable parse_linkage(std::span<const uint8_t> input)
{
    const auto image = parse(input);
    const detail::Reader reader{input};
    const uint64_t pe = reader.u32(60), optional = pe + 24;
    const auto count = reader.u32(optional + 108);
    auto directory = [&](unsigned index) -> Directory
    {
        if (count <= index)
            return {};
        Directory value{reader.u32(optional + 112 + index * 8),
                        reader.u32(optional + 116 + index * 8)};
        if (bool(value.rva) != bool(value.size))
            fail("linkage_directory");
        if (value.size > max_linkage_metadata)
            fail("linkage_metadata_limit");
        return value;
    };
    if (directory(11).rva)
        fail("linkage_bound_unsupported");
    if (directory(13).rva)
        fail("linkage_delay_unsupported");
    const auto imports = directory(1), relocs = directory(5), iat = directory(12);
    Inspector inspect{image, reader, 0, 0, {}, {}};
    LinkageTable result;
    result.imports_present_ = bool(imports.rva);
    result.relocs_present_ = bool(relocs.rva);
    result.iat_present_ = bool(iat.rva);
    if (iat.rva)
    {
        if (iat.rva % 8 || iat.size % 8)
            fail("linkage_iat_alignment");
        (void)inspect.data(iat.rva, iat.size);
    }
    if (imports.rva)
    {
        if (imports.rva % 4 || imports.size < 20)
            fail("linkage_import_directory");
        const auto base = inspect.data(imports.rva, imports.size);
        inspect.reserve(imports.rva, imports.size);
        bool terminated = false;
        std::set<std::string> modules;
        uint32_t offset = 0;
        for (; uint64_t{offset} + 20 <= imports.size; offset += 20)
        {
            const auto at = uint64_t{base} + offset;
            const auto lookup = reader.u32(at), stamp = reader.u32(at + 4),
                       forward = reader.u32(at + 8);
            const auto name = reader.u32(at + 12), slots = reader.u32(at + 16);
            if (!(lookup || stamp || forward || name || slots))
            {
                terminated = true;
                offset += 20;
                break;
            }
            if (stamp)
                fail("linkage_bound_unsupported");
            if (result.modules_.size() >= max_import_modules)
                fail("linkage_module_limit");
            if (!name || !slots || slots % 8 || (lookup && lookup % 8))
                fail("linkage_thunk_alignment");
            ImportModule module;
            module.name = inspect.string(name, 128);
            if (!modules.insert(module_key(module.name)).second)
                fail("linkage_duplicate_module");
            inspect.reserve(name, static_cast<uint32_t>(module.name.size() + 1));
            module.lookup_rva = lookup ? lookup : slots;
            module.iat_rva = slots;
            module.lookup_from_iat = !lookup;
            std::set<std::string> selectors;
            for (uint32_t index = 0;; ++index)
            {
                const auto lookup_slot = add(module.lookup_rva, uint64_t{index} * 8);
                const auto iat_slot = add(slots, uint64_t{index} * 8);
                const auto value = reader.u64(inspect.data(lookup_slot, 8));
                const auto iat_value = reader.u64(inspect.data(iat_slot, 8));
                if (value != iat_value)
                    fail("linkage_iat_mismatch");
                if (!value)
                {
                    if (!index)
                        fail("linkage_empty_module");
                    const auto size = (index + 1) * 8;
                    (void)inspect.data(module.lookup_rva, size);
                    (void)inspect.data(slots, size);
                    inspect.reserve(module.lookup_rva, size);
                    if (slots != module.lookup_rva)
                        inspect.reserve(slots, size);
                    if (iat.rva &&
                        (slots < iat.rva || uint64_t{slots} + size > uint64_t{iat.rva} + iat.size))
                        fail("linkage_iat_envelope");
                    module.symbol_count = index;
                    break;
                }
                if (result.imports_.size() >= max_import_slots)
                    fail("linkage_import_limit");
                ImportSlot slot;
                slot.rva = iat_slot;
                slot.lookup_rva = lookup_slot;
                slot.module_index = static_cast<uint32_t>(result.modules_.size());
                std::string selector;
                if (value & (uint64_t{1} << 63))
                {
                    if (value & 0x7fffffffffff0000ull)
                        fail("linkage_thunk_reserved_bits");
                    slot.by_ordinal = true;
                    slot.ordinal = static_cast<uint16_t>(value);
                    selector = "ordinal:" + std::to_string(slot.ordinal);
                }
                else
                {
                    if (value > 0x7fffffffull)
                        fail("linkage_thunk_reserved_bits");
                    const auto &hint = inspect.hint(static_cast<uint32_t>(value));
                    inspect.string_budget(hint.name.size() + 1);
                    slot.name = hint.name;
                    slot.hint = hint.hint;
                    selector = "name:" + slot.name;
                }
                if (!selectors.insert(selector).second)
                    fail("linkage_duplicate_import");
                result.imports_.push_back(std::move(slot));
            }
            result.modules_.push_back(std::move(module));
        }
        if (!terminated)
            fail("linkage_import_terminator");
        for (; offset < imports.size; ++offset)
            if (reader.u8(uint64_t{base} + offset))
                fail("linkage_import_trailing_data");
    }
    if (relocs.rva)
    {
        if (reader.u16(pe + 22) & 1)
            fail("linkage_relocations_stripped");
        if (relocs.rva % 4 || relocs.size % 4)
            fail("linkage_relocation_alignment");
        const auto base = inspect.data(relocs.rva, relocs.size);
        inspect.reserve(relocs.rva, relocs.size);
        uint32_t offset = 0;
        while (offset < relocs.size)
        {
            if (result.blocks_ >= max_relocation_blocks)
                fail("linkage_relocation_block_limit");
            if (relocs.size - offset < 8)
                fail("linkage_relocation_block");
            const auto at = uint64_t{base} + offset;
            const auto page = reader.u32(at), size = reader.u32(at + 4);
            if (page % 4096 || size < 8 || size % 4 || size > relocs.size - offset)
                fail("linkage_relocation_block");
            ++result.blocks_;
            for (uint32_t entry = 8; entry < size; entry += 2)
            {
                const auto value = reader.u16(at + entry);
                const auto kind = value >> 12;
                if (!kind)
                {
                    ++result.padding_;
                    continue;
                }
                if (kind != 10)
                    fail("linkage_relocation_type_unsupported");
                if (result.relocations_.size() >= max_relocations)
                    fail("linkage_relocation_limit");
                const auto target = add(page, value & 4095);
                const auto span = image.locate(target, 8);
                if (!span.file_offset || span.kind == RegionKind::headers)
                    fail("linkage_relocation_target");
                result.relocations_.push_back({target, 10, 8});
            }
            offset += size;
        }
    }
    std::sort(result.imports_.begin(), result.imports_.end(),
              [](const auto &a, const auto &b) { return a.rva < b.rva; });
    std::sort(result.relocations_.begin(), result.relocations_.end(),
              [](const auto &a, const auto &b) { return a.rva < b.rva; });
    for (size_t i = 1; i < result.relocations_.size(); ++i)
        if (uint64_t{result.relocations_[i - 1].rva} + 8 > result.relocations_[i].rva)
            fail("linkage_relocation_overlap");
    result.metadata_bytes_ = inspect.bytes;
    return result;
}
} // namespace nf::image
