#include "test.hpp"
#include <neonforge/unwind.hpp>
#include <random>
#include <tuple>

using namespace nf::image;
using Bytes = std::vector<uint8_t>;
static void w16(Bytes &b, size_t at, uint16_t value)
{
    b.at(at) = static_cast<uint8_t>(value);
    b.at(at + 1) = static_cast<uint8_t>(value >> 8);
}
static void w32(Bytes &b, size_t at, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        b.at(at + i) = static_cast<uint8_t>(value >> (8 * i));
}
static void triple(Bytes &b, size_t at, uint32_t begin, uint32_t end, uint32_t info)
{
    w32(b, at, begin);
    w32(b, at + 4, end);
    w32(b, at + 8, info);
}
static Bytes fixture()
{
    Bytes b(0x800);
    w16(b, 0, 0x5a4d);
    w32(b, 60, 0x80);
    w32(b, 0x80, 0x4550);
    w16(b, 0x84, 0x8664);
    w16(b, 0x86, 2);
    w16(b, 0x94, 240);
    w16(b, 0x96, 0x2022);
    constexpr size_t o = 0x98, s = o + 240;
    w16(b, o, 0x20b);
    w32(b, o + 32, 4096);
    w32(b, o + 36, 512);
    w32(b, o + 56, 0x3000);
    w32(b, o + 60, 512);
    w32(b, o + 108, 16);
    w32(b, o + 136, 0x2000);
    w32(b, o + 140, 24);
    for (auto [at, va, vs, raw, pos, flags] :
         std::vector<std::tuple<size_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>>{
             {s, 0x1000, 0x200, 0x200, 0x200, 0x60000020},
             {s + 40, 0x2000, 0x400, 0x400, 0x400, 0x40000040}})
    {
        w32(b, at + 8, vs);
        w32(b, at + 12, va);
        w32(b, at + 16, raw);
        w32(b, at + 20, pos);
        w32(b, at + 36, flags);
    }
    triple(b, 0x400, 0x1000, 0x1020, 0x2040);
    triple(b, 0x40c, 0x1040, 0x1060, 0x2050);
    b[0x440] = 0x19;
    b[0x441] = 4;
    b[0x442] = 1;
    b[0x444] = 4;
    b[0x445] = 0x32;
    w32(b, 0x448, 0x1080);
    b[0x450] = 0x21;
    triple(b, 0x454, 0x1000, 0x1020, 0x2040);
    return b;
}
static bool refused(const Bytes &b)
{
    try
    {
        (void)parse_unwind(b);
        return false;
    }
    catch (const Error &)
    {
        return true;
    }
}
TEST(unwind_declared_ranges_primary_handlers_and_half_open_lookup)
{
    const auto table = parse_unwind(fixture());
    CHECK(table.functions().size() == 2);
    CHECK(table.unwind_info_count() == 2);
    const auto *a = table.function_at(0x1000), *b = table.function_at(0x1050);
    CHECK(a && b);
    CHECK(a->begin_rva == 0x1000 && a->end_rva == 0x1020 && a->operation_count == 1 &&
          a->code_slots == 1);
    CHECK(b->chain_depth == 1 && b->primary_begin_rva == 0x1000 && b->handler_rva == 0x1080 &&
          b->primary_flags == 3);
    CHECK(table.function_at(0x101f));
    CHECK(!table.function_at(0x1020));
    CHECK(!table.function_at(0x1060));
    CHECK(!table.function_at(0xffffffff));
}
TEST(unwind_absence_does_not_infer_function_or_leaf_boundaries)
{
    auto b = fixture();
    w32(b, 0x98 + 136, 0);
    w32(b, 0x98 + 140, 0);
    auto table = parse_unwind(b);
    CHECK(table.functions().empty());
    CHECK(!table.function_at(0x1000));
    CHECK(table.metadata_bytes() == 0);
    b = fixture();
    w32(b, 0x98 + 108, 3);
    CHECK(parse_unwind(b).functions().empty());
}
TEST(unwind_partial_unaligned_truncated_and_oversized_tables_are_refused)
{
    for (auto [at, value] : std::vector<std::pair<size_t, uint32_t>>{{0x98 + 136, 0},
                                                                     {0x98 + 140, 0},
                                                                     {0x98 + 136, 0x2001},
                                                                     {0x98 + 140, 25},
                                                                     {0x98 + 140, 131073 * 12},
                                                                     {0x98 + 136, 0xfffffffc},
                                                                     {0x98 + 140, 0x400}})
    {
        auto b = fixture();
        w32(b, at, value);
        CHECK(refused(b));
    }
}
TEST(unwind_top_level_ranges_must_be_sorted_nonoverlapping_and_code_backed)
{
    for (auto [at, value] : std::vector<std::pair<size_t, uint32_t>>{{0x404, 0x1000},
                                                                     {0x404, 0x1201},
                                                                     {0x40c, 0x1010},
                                                                     {0x40c, 0x0fff},
                                                                     {0x400, 0x2000},
                                                                     {0x408, 0x2000},
                                                                     {0x408, 0x2041}})
    {
        auto b = fixture();
        w32(b, at, value);
        CHECK(refused(b));
    }
    auto b = fixture();
    w32(b, 0x98 + 240 + 36, 0xe0000020);
    CHECK(refused(b));
}
TEST(unwind_unknown_versions_flags_and_metadata_permissions_are_refused)
{
    for (auto value : {0u, 2u, 3u, 0x39u, 0x41u})
    {
        auto b = fixture();
        b[0x440] = static_cast<uint8_t>(value);
        CHECK(refused(b));
    }
    for (auto flags : {0xc0000040u, 0x60000040u, 0u})
    {
        auto b = fixture();
        w32(b, 0x98 + 240 + 40 + 36, flags);
        CHECK(refused(b));
    }
    auto b = fixture();
    w32(b, 0x448, 0x2000);
    CHECK(refused(b));
}
TEST(unwind_opcode_argument_slots_are_not_instruction_offsets)
{
    auto b = fixture();
    b[0x440] = 1;
    b[0x442] = 4;
    b[0x444] = 4;
    b[0x445] = 1;
    w16(b, 0x446, 0xffff);
    b[0x448] = 1;
    b[0x449] = 0x30;
    b[0x44a] = 0;
    b[0x44b] = 0x32;
    const auto table = parse_unwind(b);
    CHECK(table.functions()[0].operation_count == 3);
    CHECK(table.functions()[0].code_slots == 4);
}
TEST(unwind_bad_slot_width_order_registers_and_reserved_opinfo_are_refused)
{
    for (auto opcode : {1u, 6u, 7u, 11u, 15u, 0x00u, 0x14u, 0x18u, 0x13u, 0x2au})
    {
        auto b = fixture();
        b[0x445] = static_cast<uint8_t>(opcode);
        CHECK(refused(b));
    }
    auto b = fixture();
    b[0x444] = 5;
    CHECK(refused(b));
    b = fixture();
    b[0x440] = 1;
    b[0x442] = 2;
    b[0x444] = 1;
    b[0x445] = 0x32;
    b[0x446] = 4;
    b[0x447] = 0x30;
    CHECK(refused(b));
}
TEST(unwind_frame_declarations_and_chain_frame_agreement_are_checked)
{
    auto b = fixture();
    b[0x440] = 1;
    b[0x443] = 0x15;
    b[0x445] = 3;
    b[0x453] = 0x15;
    auto table = parse_unwind(b);
    CHECK(table.functions()[0].frame_register == 5 &&
          table.functions()[0].frame_offset_bytes == 16);
    b[0x453] = 0;
    CHECK(refused(b));
    b = fixture();
    b[0x443] = 0x10;
    CHECK(refused(b));
    b = fixture();
    b[0x443] = 1;
    CHECK(refused(b));
}
TEST(unwind_shared_info_does_not_reuse_another_functions_primary_range)
{
    auto b = fixture();
    w32(b, 0x414, 0x2040);
    auto table = parse_unwind(b);
    CHECK(table.unwind_info_count() == 1);
    CHECK(table.functions()[0].primary_begin_rva == 0x1000);
    CHECK(table.functions()[1].primary_begin_rva == 0x1040 &&
          table.functions()[1].chain_depth == 0);
}
TEST(unwind_embedded_primary_records_need_not_be_top_level_entries)
{
    auto b = fixture();
    triple(b, 0x454, 0x1010, 0x1030, 0x2040);
    auto table = parse_unwind(b);
    CHECK(table.functions()[1].primary_begin_rva == 0x1010 &&
          table.functions()[1].primary_end_rva == 0x1030);
}
TEST(unwind_chain_cycles_and_overlapping_info_are_refused)
{
    auto b = fixture();
    w32(b, 0x45c, 0x2050);
    CHECK(refused(b));
    b = fixture();
    b[0x440] = 0x21;
    b[0x442] = 0;
    triple(b, 0x444, 0x1040, 0x1060, 0x2050);
    CHECK(refused(b));
    b = fixture();
    w32(b, 0x414, 0x2044);
    CHECK(refused(b));
}
static Bytes long_chain(unsigned depth)
{
    auto b = fixture();
    b.resize(0x1400);
    w32(b, 0x98 + 56, 0x4000);
    w32(b, 0x98 + 240 + 40 + 8, 0x1000);
    w32(b, 0x98 + 240 + 40 + 16, 0x1000);
    w32(b, 0x408, 0x2100);
    for (unsigned i = 0; i <= depth; ++i)
    {
        size_t at = 0x500 + i * 16;
        b[at] = i == depth ? 1 : 0x21;
        if (i < depth)
            triple(b, at + 4, 0x1000, 0x1020, 0x2100 + (i + 1) * 16);
    }
    return b;
}
TEST(unwind_chain_depth_is_bounded_without_recursive_execution)
{
    CHECK(parse_unwind(long_chain(64)).functions()[0].chain_depth == 64);
    CHECK(refused(long_chain(65)));
}
TEST(unwind_chain_depth_limit_also_applies_to_cached_parents)
{
    auto b = long_chain(64);
    w32(b, 0x45c, 0x2100);
    CHECK(refused(b));
}
TEST(unwind_far_offsets_and_large_allocation_operands_are_checked)
{
    auto make = [](uint8_t opcode, uint32_t operand)
    {
        auto b = fixture();
        b[0x440] = 1;
        b[0x442] = 3;
        b[0x445] = opcode;
        w32(b, 0x446, operand);
        return b;
    };
    CHECK(!refused(make(0x35, 16)));
    CHECK(refused(make(0x35, 3)));
    CHECK(!refused(make(0x69, 32)));
    CHECK(refused(make(0x69, 8)));
    CHECK(!refused(make(0x11, 0x80000)));
    CHECK(refused(make(0x11, 0)));
    CHECK(refused(make(0x11, 7)));
}
TEST(unwind_metadata_is_owned_after_input_release)
{
    auto b = fixture();
    auto table = parse_unwind(b);
    b.clear();
    auto copy = table;
    CHECK(copy.function_at(0x1050)->primary_begin_rva == 0x1000);
}
TEST(unwind_seeded_mutations_and_truncations_remain_bounded)
{
    auto seed = fixture();
    std::mt19937 random(1313231171);
    for (size_t i = 0; i < seed.size(); ++i)
    {
        auto b = seed;
        b.resize(i);
        try
        {
            auto t = parse_unwind(b);
            CHECK(t.functions().size() <= 131072);
        }
        catch (const Error &)
        {
        }
    }
    for (unsigned i = 0; i < 3000; ++i)
    {
        auto b = seed;
        b[random() % b.size()] = static_cast<uint8_t>(random());
        try
        {
            auto t = parse_unwind(b);
            CHECK(t.unwind_info_count() <= 131072);
            CHECK(t.metadata_bytes() <= 32 * 1024 * 1024);
        }
        catch (const Error &)
        {
        }
    }
}
int main() { return run_tests(); }
