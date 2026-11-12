#include "image_bytes.hpp"
#include <algorithm>
#include <array>
#include <map>
#include <neonforge/unwind.hpp>
#include <optional>

namespace nf::image
{
namespace
{
[[noreturn]] void fail(const char *reason) { throw Error(reason); }
bool nonvolatile_gpr(unsigned reg)
{
    return reg == 3 || reg == 4 || reg == 5 || reg == 6 || reg == 7 || (reg >= 12 && reg <= 15);
}
struct RuntimeEntry
{
    uint32_t begin{}, end{}, unwind{};
};
struct Info
{
    uint32_t rva{}, handler{}, effective_handler{};
    uint8_t flags{}, prolog{}, slots{}, frame{}, depth{}, state{}, primary_flags{};
    uint16_t operations{};
    std::optional<RuntimeEntry> chain, primary;
};
struct Inspector
{
    const Image &image;
    detail::Reader in;
    uint64_t budget = 0;
    std::map<uint32_t, uint64_t> ranges;
    std::map<uint32_t, Info> infos;

    uint32_t metadata(uint32_t rva, uint32_t size) const
    {
        if (!rva || rva % 4)
            fail("unwind_metadata_alignment");
        const auto span = image.locate(rva, size);
        if (!span.file_offset || span.kind != RegionKind::data || !span.readable || span.writable ||
            span.executable)
            fail("unwind_metadata_region");
        return *span.file_offset;
    }
    void reserve_range(uint32_t rva, uint32_t size)
    {
        const auto end = uint64_t{rva} + size;
        auto next = ranges.lower_bound(rva);
        if ((next != ranges.end() && next->first < end) ||
            (next != ranges.begin() && std::prev(next)->second > rva))
            fail("unwind_metadata_overlap");
        if (size > max_unwind_metadata - budget)
            fail("unwind_metadata_limit");
        ranges.emplace(rva, end);
        budget += size;
    }
    RuntimeEntry entry(uint64_t offset) const
    {
        return {in.u32(offset), in.u32(offset + 4), in.u32(offset + 8)};
    }
    void validate_entry(const RuntimeEntry &function) const
    {
        if (!function.begin || function.end <= function.begin)
            fail("unwind_function_range");
        (void)image.code_span(function.begin, function.end - function.begin);
        if (!function.unwind || function.unwind % 4)
            fail("unwind_metadata_alignment");
    }
    Info &get(uint32_t rva)
    {
        if (auto found = infos.find(rva); found != infos.end())
            return found->second;
        if (infos.size() >= max_runtime_functions)
            fail("unwind_info_limit");
        const auto start = metadata(rva, 4);
        const auto header = in.u8(start);
        if ((header & 7) != 1)
            fail("unwind_version_unsupported");
        Info value;
        value.rva = rva;
        value.flags = header >> 3;
        value.prolog = in.u8(start + 1);
        value.slots = in.u8(start + 2);
        value.frame = in.u8(start + 3);
        if (value.flags & ~7u || ((value.flags & 4) && (value.flags & 3)))
            fail("unwind_flags");
        const auto frame_register = value.frame & 15;
        if ((!frame_register && value.frame) ||
            (frame_register && !nonvolatile_gpr(frame_register)))
            fail("unwind_frame");
        const uint32_t code_bytes = ((uint32_t{value.slots} + 1) & ~1u) * 2;
        const auto size =
            4 + code_bytes + ((value.flags & 4) ? 12u : ((value.flags & 3) ? 4u : 0u));
        (void)metadata(rva, size);
        reserve_range(rva, size);
        unsigned previous = 256, frames = 0;
        for (unsigned slot = 0; slot < value.slots;)
        {
            const auto at = uint64_t{start} + 4 + slot * 2;
            const auto offset = in.u8(at);
            const auto operation = in.u8(at + 1) & 15, operand = in.u8(at + 1) >> 4;
            if (offset > value.prolog || offset > previous)
                fail("unwind_code_order");
            previous = offset;
            unsigned width = 1;
            switch (operation)
            {
            case 0:
                if (!nonvolatile_gpr(operand))
                    fail("unwind_register");
                break;
            case 1:
                if (operand > 1)
                    fail("unwind_operation_info");
                width = operand ? 3 : 2;
                break;
            case 2:
                break;
            case 3:
                if (operand || !frame_register || ++frames > 1)
                    fail("unwind_frame");
                break;
            case 4:
            case 5:
                if (!nonvolatile_gpr(operand))
                    fail("unwind_register");
                width = operation == 4 ? 2 : 3;
                break;
            case 8:
            case 9:
                if (operand < 6)
                    fail("unwind_register");
                width = operation == 8 ? 2 : 3;
                break;
            case 10:
                if (operand > 1)
                    fail("unwind_operation_info");
                break;
            default:
                fail("unwind_opcode_unsupported");
            }
            if (width > unsigned(value.slots) - slot)
                fail("unwind_code_slots");
            if (operation == 1)
            {
                const auto allocation = operand ? in.u32(at + 2) : uint32_t{in.u16(at + 2)} * 8;
                if (!allocation || allocation % 8)
                    fail("unwind_allocation");
            }
            if ((operation == 5 && in.u32(at + 2) % 8) || (operation == 9 && in.u32(at + 2) % 16))
                fail("unwind_save_alignment");
            ++value.operations;
            slot += width;
        }
        if (frame_register && !frames && !(value.flags & 4))
            fail("unwind_frame");
        const auto tail = uint64_t{start} + 4 + code_bytes;
        if (value.flags & 4)
        {
            value.chain = entry(tail);
            validate_entry(*value.chain);
        }
        else if (value.flags & 3)
        {
            value.handler = in.u32(tail);
            (void)image.code_span(value.handler, 1);
        }
        return infos.emplace(rva, std::move(value)).first->second;
    }
    void validate_prolog(const RuntimeEntry &function, const Info &info) const
    {
        if (info.prolog > function.end - function.begin)
            fail("unwind_prolog_range");
    }
    Info &resolve(const RuntimeEntry &function)
    {
        auto &initial = get(function.unwind);
        validate_prolog(function, initial);
        if (initial.state == 2)
            return initial;
        std::array<uint32_t, max_unwind_chain_depth + 1> stack{function.unwind};
        size_t depth = 1;
        initial.state = 1;
        while (depth)
        {
            auto &node = infos.at(stack[depth - 1]);
            if (node.chain)
            {
                auto &parent = get(node.chain->unwind);
                validate_prolog(*node.chain, parent);
                if (parent.frame != node.frame)
                    fail("unwind_chain_frame");
                if (parent.state == 1)
                    fail("unwind_chain_cycle");
                if (!parent.state)
                {
                    if (depth >= stack.size())
                        fail("unwind_chain_depth");
                    parent.state = 1;
                    stack[depth++] = parent.rva;
                    continue;
                }
                if (parent.depth >= max_unwind_chain_depth)
                    fail("unwind_chain_depth");
                node.depth = static_cast<uint8_t>(parent.depth + 1);
                node.primary = parent.primary ? parent.primary : node.chain;
                node.effective_handler = parent.effective_handler;
                node.primary_flags = parent.primary_flags;
            }
            else
            {
                node.effective_handler = node.handler;
                node.primary_flags = node.flags;
            }
            node.state = 2;
            --depth;
        }
        return initial;
    }
};
} // namespace

const UnwindFunction *UnwindTable::function_at(uint32_t rva) const noexcept
{
    auto found =
        std::upper_bound(functions_.begin(), functions_.end(), rva,
                         [](uint32_t at, const UnwindFunction &f) { return at < f.begin_rva; });
    if (found == functions_.begin())
        return nullptr;
    --found;
    return rva < found->end_rva ? &*found : nullptr;
}
UnwindTable parse_unwind(std::span<const uint8_t> bytes)
{
    const auto image = parse(bytes);
    const detail::Reader reader{bytes};
    const uint64_t optional = uint64_t{reader.u32(60)} + 24;
    UnwindTable result;
    if (reader.u32(optional + 108) <= 3)
        return result;
    const auto rva = reader.u32(optional + 136), size = reader.u32(optional + 140);
    if (!rva && !size)
        return result;
    if (!rva || !size || size % 12)
        fail("unwind_directory");
    if (size / 12 > max_runtime_functions)
        fail("unwind_function_limit");
    Inspector inspector{image, reader, 0, {}, {}};
    const auto file = inspector.metadata(rva, size);
    inspector.reserve_range(rva, size);
    std::vector<RuntimeEntry> entries;
    entries.reserve(size / 12);
    uint32_t previous_end = 0;
    for (uint32_t offset = 0; offset < size; offset += 12)
    {
        auto function = inspector.entry(uint64_t{file} + offset);
        inspector.validate_entry(function);
        if (function.begin < previous_end)
            fail("unwind_function_overlap");
        previous_end = function.end;
        entries.push_back(function);
    }
    result.functions_.reserve(entries.size());
    for (const auto &function : entries)
    {
        const auto &info = inspector.resolve(function);
        const auto primary = info.primary.value_or(function);
        result.functions_.push_back({function.begin, function.end, function.unwind, primary.begin,
                                     primary.end, primary.unwind, info.effective_handler,
                                     info.operations, 1, info.flags, info.primary_flags,
                                     info.prolog, info.slots, static_cast<uint8_t>(info.frame & 15),
                                     static_cast<uint8_t>((info.frame >> 4) * 16), info.depth});
    }
    result.info_count_ = inspector.infos.size();
    result.metadata_bytes_ = inspector.budget;
    return result;
}
} // namespace nf::image
