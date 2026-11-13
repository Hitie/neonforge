#include "test.hpp"
#include <cstring>
#include <neonforge/linkage.hpp>
#include <random>
#include <tuple>
using namespace nf::image;
using Bytes = std::vector<uint8_t>;
static void u16(Bytes &b, size_t at, uint16_t n)
{
    b.at(at) = static_cast<uint8_t>(n);
    b.at(at + 1) = static_cast<uint8_t>(n >> 8);
}
static void u32(Bytes &b, size_t at, uint32_t n)
{
    for (unsigned i = 0; i < 4; ++i)
        b.at(at + i) = static_cast<uint8_t>(n >> (8 * i));
}
static void u64(Bytes &b, size_t at, uint64_t n)
{
    for (unsigned i = 0; i < 8; ++i)
        b.at(at + i) = static_cast<uint8_t>(n >> (8 * i));
}
static void text(Bytes &b, size_t at, const char *s)
{
    std::memcpy(b.data() + at, s, std::strlen(s) + 1);
}
static Bytes fixture()
{
    Bytes b(0xa00);
    u16(b, 0, 0x5a4d);
    u32(b, 60, 0x80);
    u32(b, 0x80, 0x4550);
    u16(b, 0x84, 0x8664);
    u16(b, 0x86, 3);
    u16(b, 0x94, 240);
    u16(b, 0x96, 0x2022);
    constexpr size_t o = 0x98, s = o + 240;
    u16(b, o, 0x20b);
    u32(b, o + 32, 4096);
    u32(b, o + 36, 512);
    u32(b, o + 56, 0x4000);
    u32(b, o + 60, 512);
    u32(b, o + 108, 16);
    for (auto [index, rva, size] : std::vector<std::tuple<unsigned, uint32_t, uint32_t>>{
             {1, 0x2000, 40}, {5, 0x2100, 12}, {12, 0x3000, 24}})
    {
        u32(b, o + 112 + index * 8, rva);
        u32(b, o + 116 + index * 8, size);
    }
    for (auto [at, va, vs, raw, pos, flags] :
         std::vector<std::tuple<size_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>>{
             {s, 0x1000, 512, 512, 0x200, 0x60000020},
             {s + 40, 0x2000, 0x400, 0x400, 0x400, 0x40000040},
             {s + 80, 0x3000, 512, 512, 0x800, 0xc0000040}})
    {
        u32(b, at + 8, vs);
        u32(b, at + 12, va);
        u32(b, at + 16, raw);
        u32(b, at + 20, pos);
        u32(b, at + 36, flags);
    }
    u32(b, 0x400, 0x2040);
    u32(b, 0x40c, 0x2080);
    u32(b, 0x410, 0x3000);
    u64(b, 0x440, 0x20a0);
    u64(b, 0x448, 0x800000000000002aull);
    u64(b, 0x800, 0x20a0);
    u64(b, 0x808, 0x800000000000002aull);
    text(b, 0x480, "ORIGINAL.dll");
    u16(b, 0x4a0, 7);
    text(b, 0x4a2, "original_entry");
    u32(b, 0x500, 0x3000);
    u32(b, 0x504, 12);
    u16(b, 0x508, 0xa100);
    u64(b, 0x900, 0x140001000ull);
    return b;
}
static bool refused(const Bytes &b)
{
    try
    {
        (void)parse_linkage(b);
        return false;
    }
    catch (const Error &)
    {
        return true;
    }
}
TEST(linkage_owned_name_ordinal_and_dir64_metadata)
{
    const auto table = parse_linkage(fixture());
    CHECK(table.modules().size() == 1 && table.imports().size() == 2 &&
          table.relocations().size() == 1);
    CHECK(table.modules()[0].name == "ORIGINAL.dll" && table.modules()[0].symbol_count == 2);
    CHECK(table.imports()[0].name == "original_entry" && table.imports()[0].hint == 7);
    CHECK(table.imports()[1].by_ordinal && table.imports()[1].ordinal == 42);
    CHECK(table.relocations()[0].rva == 0x3100 && table.relocations()[0].type == 10);
}
TEST(linkage_covering_queries_use_half_open_eight_byte_slots)
{
    const auto table = parse_linkage(fixture());
    CHECK(table.import_at(0x3007) == &table.imports()[0]);
    CHECK(table.import_at(0x3008) == &table.imports()[1]);
    CHECK(!table.import_at(0x3010));
    CHECK(table.relocation_at(0x3107));
    CHECK(!table.relocation_at(0x3108));
    CHECK(!table.import_at(0xffffffff));
}
TEST(linkage_absent_directories_and_abs_only_blocks_are_distinct)
{
    auto b = fixture();
    for (auto index : {1, 5, 12})
    {
        u32(b, 0x98 + 112 + index * 8, 0);
        u32(b, 0x98 + 116 + index * 8, 0);
    }
    auto absent = parse_linkage(b);
    CHECK(absent.imports().empty() && absent.relocations().empty() && absent.metadata_bytes() == 0);
    CHECK(!absent.has_import_directory() && !absent.has_relocation_directory());
    b = fixture();
    u16(b, 0x508, 0x0777);
    auto padded = parse_linkage(b);
    CHECK(padded.relocations().empty() && padded.relocation_blocks() == 1 &&
          padded.absolute_padding() == 2 && padded.has_relocation_directory());
}
TEST(linkage_iat_fallback_and_explicit_alias_preserve_lookup_origin)
{
    auto b = fixture();
    u32(b, 0x400, 0);
    auto fallback = parse_linkage(b);
    CHECK(fallback.modules()[0].lookup_from_iat);
    CHECK(fallback.imports()[0].lookup_rva == fallback.imports()[0].rva);
    b = fixture();
    u32(b, 0x400, 0x3000);
    auto alias = parse_linkage(b);
    CHECK(!alias.modules()[0].lookup_from_iat);
    CHECK(alias.imports()[0].lookup_rva == alias.imports()[0].rva);
}
TEST(linkage_directory_pairs_limits_alignment_and_terminators_are_checked)
{
    for (auto [at, n] : std::vector<std::pair<size_t, uint32_t>>{{0x98 + 120, 0},
                                                                 {0x98 + 124, 0},
                                                                 {0x98 + 120, 0x2001},
                                                                 {0x98 + 124, 20},
                                                                 {0x98 + 124, 32 * 1024 * 1024 + 1},
                                                                 {0x98 + 208, 0x3001},
                                                                 {0x98 + 212, 23}})
    {
        auto b = fixture();
        u32(b, at, n);
        CHECK(refused(b));
    }
    auto b = fixture();
    u32(b, 0x414, 1);
    CHECK(refused(b));
}
TEST(linkage_bound_delay_and_foreign_relocation_types_are_refused)
{
    for (auto index : {11, 13})
    {
        auto b = fixture();
        u32(b, 0x98 + 112 + index * 8, 0x2200);
        u32(b, 0x98 + 116 + index * 8, 32);
        CHECK(refused(b));
    }
    auto b = fixture();
    u32(b, 0x404, 1);
    CHECK(refused(b));
    b = fixture();
    u16(b, 0x508, 0x3100);
    CHECK(refused(b));
    b = fixture();
    u16(b, 0x96, 0x2023);
    CHECK(refused(b));
}
TEST(linkage_reserved_thunk_bits_and_iat_contents_are_checked)
{
    for (auto value : {0x80000000ull, 0x800000000001002aull, 0x100000000ull})
    {
        auto b = fixture();
        u64(b, 0x440, value);
        u64(b, 0x800, value);
        CHECK(refused(b));
    }
    for (auto [at, value] : std::vector<std::pair<size_t, uint64_t>>{
             {0x800, 0x20b0}, {0x810, 0x20a0}, {0x450, 0x20a0}})
    {
        auto b = fixture();
        u64(b, at, value);
        CHECK(refused(b));
    }
    auto b = fixture();
    u32(b, 0x400, 0x2041);
    CHECK(refused(b));
}
TEST(linkage_duplicate_selectors_and_module_case_aliases_are_refused)
{
    auto b = fixture();
    u64(b, 0x448, 0x20a0);
    u64(b, 0x808, 0x20a0);
    CHECK(refused(b));
    b = fixture();
    u32(b, 0x98 + 124, 60);
    u32(b, 0x414, 0x2040);
    u32(b, 0x420, 0x20c0);
    u32(b, 0x424, 0x3000);
    text(b, 0x4c0, "original.DLL");
    CHECK(refused(b));
}
static Bytes two_modules()
{
    auto b = fixture();
    u32(b, 0x98 + 124, 60);
    u32(b, 0x98 + 212, 48);
    u32(b, 0x414, 0x2060);
    u32(b, 0x420, 0x20c0);
    u32(b, 0x424, 0x3020);
    text(b, 0x4c0, "SECOND.dll");
    u64(b, 0x460, 0x20a0);
    u64(b, 0x820, 0x20a0);
    return b;
}
TEST(linkage_exact_hint_records_can_be_shared_across_distinct_modules)
{
    auto table = parse_linkage(two_modules());
    CHECK(table.modules().size() == 2 && table.imports().size() == 3);
    CHECK(table.imports()[0].name == table.imports()[2].name &&
          table.imports()[2].module_index == 1);
}
TEST(linkage_sorting_iat_slots_keeps_original_module_indexes)
{
    auto b = two_modules();
    u32(b, 0x410, 0x3020);
    u32(b, 0x424, 0x3000);
    u32(b, 0x98 + 212, 56);
    u64(b, 0x800, 0x20a0);
    u64(b, 0x808, 0);
    u64(b, 0x820, 0x20a0);
    u64(b, 0x828, 0x800000000000002aull);
    u64(b, 0x830, 0);
    auto table = parse_linkage(b);
    CHECK(table.import_at(0x3000)->module_index == 1);
    CHECK(table.import_at(0x3020)->module_index == 0);
}
TEST(linkage_structural_aliases_and_iat_envelope_escapes_are_refused)
{
    auto b = fixture();
    u32(b, 0x400, 0x2000);
    CHECK(refused(b));
    b = fixture();
    text(b, 0x480, "AAORIGINAL.dll");
    u64(b, 0x440, 0x2080);
    u64(b, 0x800, 0x2080);
    CHECK(refused(b));
    b = fixture();
    u32(b, 0x98 + 212, 16);
    CHECK(refused(b));
    b = fixture();
    u32(b, 0x98 + 208, 0x3008);
    CHECK(refused(b));
}
TEST(linkage_names_are_bounded_basename_ascii_and_hints_aligned)
{
    for (auto name :
         {"../other.dll", "C:other.dll", "NUL.dll", "com1.dll", "original.dll.", "original dll"})
    {
        auto b = fixture();
        text(b, 0x480, name);
        CHECK(refused(b));
    }
    auto b = fixture();
    u64(b, 0x440, 0x20a1);
    u64(b, 0x800, 0x20a1);
    CHECK(refused(b));
    b = fixture();
    b[0x4a2] = 0;
    CHECK(refused(b));
    b = fixture();
    b[0x4a2] = 0x80;
    CHECK(refused(b));
}
TEST(linkage_relocation_blocks_targets_and_overlap_are_bounded)
{
    for (auto [at, value] : std::vector<std::pair<size_t, uint32_t>>{
             {0x500, 0x3001}, {0x504, 0}, {0x504, 10}, {0x504, 0x400}, {0x500, 0xfffff000}})
    {
        auto b = fixture();
        u32(b, at, value);
        CHECK(refused(b));
    }
    auto b = fixture();
    u16(b, 0x50a, 0xa104);
    CHECK(refused(b));
    b = fixture();
    u16(b, 0x50a, 0xa100);
    CHECK(refused(b));
    b = fixture();
    u32(b, 0x500, 0);
    CHECK(refused(b));
}
TEST(linkage_relocation_pages_may_be_unsorted_and_targets_unaligned)
{
    auto b = fixture();
    u32(b, 0x98 + 156, 24);
    u32(b, 0x50c, 0x1000);
    u32(b, 0x510, 12);
    u16(b, 0x514, 0xa100);
    auto table = parse_linkage(b);
    CHECK(table.relocations().size() == 2 && table.relocations()[0].rva == 0x1100);
    b = fixture();
    u16(b, 0x508, 0xa101);
    table = parse_linkage(b);
    CHECK(table.relocation_at(0x3108));
    CHECK(!table.relocation_at(0x3109));
}
TEST(linkage_zero_fill_padding_and_mixed_targets_do_not_supply_file_bytes)
{
    auto b = fixture();
    u32(b, 0x98 + 240 + 80 + 8, 0x400);
    u16(b, 0x508, 0xa200);
    CHECK(refused(b));
    b = fixture();
    u32(b, 0x98 + 240 + 80 + 8, 0x400);
    u16(b, 0x508, 0xa1fc);
    CHECK(refused(b));
    b = fixture();
    u32(b, 0x98 + 240 + 8, 0x100);
    u32(b, 0x500, 0x1000);
    u16(b, 0x508, 0xa1f8);
    CHECK(refused(b));
}
TEST(linkage_owned_strings_and_lookups_survive_input_release)
{
    auto b = two_modules();
    auto table = parse_linkage(b);
    b.clear();
    auto copy = table;
    CHECK(copy.modules()[0].name == "ORIGINAL.dll" &&
          copy.import_at(0x3020)->name == "original_entry");
}
static Bytes data_image(uint32_t payload)
{
    const uint32_t raw = (payload + 511) & ~511u;
    Bytes b(512 + raw);
    u16(b, 0, 0x5a4d);
    u32(b, 60, 0x80);
    u32(b, 0x80, 0x4550);
    u16(b, 0x84, 0x8664);
    u16(b, 0x86, 1);
    u16(b, 0x94, 240);
    u16(b, 0x96, 0x2022);
    const size_t o = 0x98, s = o + 240;
    u16(b, o, 0x20b);
    u32(b, o + 32, 4096);
    u32(b, o + 36, 512);
    u32(b, o + 56, (4096 + raw + 4095) & ~4095u);
    u32(b, o + 60, 512);
    u32(b, o + 108, 16);
    u32(b, s + 8, payload);
    u32(b, s + 12, 4096);
    u32(b, s + 16, raw);
    u32(b, s + 20, 512);
    u32(b, s + 36, 0x40000040);
    return b;
}
static Bytes many_imports(const std::vector<uint32_t> &counts)
{
    uint32_t cursor = static_cast<uint32_t>((counts.size() + 1) * 20);
    std::vector<uint32_t> names, tables;
    for (size_t i = 0; i < counts.size(); ++i)
    {
        names.push_back(cursor);
        cursor += static_cast<uint32_t>(std::string("m" + std::to_string(i) + ".dll").size() + 1);
        cursor = (cursor + 7) & ~7u;
        tables.push_back(cursor);
        cursor += (counts[i] + 1) * 8;
    }
    auto b = data_image(cursor);
    u32(b, 0x98 + 120, 4096);
    u32(b, 0x98 + 124, static_cast<uint32_t>((counts.size() + 1) * 20));
    for (size_t i = 0; i < counts.size(); ++i)
    {
        const auto at = 512 + i * 20;
        u32(b, at, 4096 + tables[i]);
        u32(b, at + 12, 4096 + names[i]);
        u32(b, at + 16, 4096 + tables[i]);
        const auto name = "m" + std::to_string(i) + ".dll";
        text(b, 512 + names[i], name.c_str());
        for (uint32_t n = 0; n < counts[i]; ++n)
            u64(b, 512 + tables[i] + n * 8, (uint64_t{1} << 63) | n);
    }
    return b;
}
TEST(linkage_module_count_accepts_limit_and_refuses_the_next_descriptor)
{
    CHECK(parse_linkage(many_imports(std::vector<uint32_t>(4096, 1))).modules().size() == 4096);
    CHECK(refused(many_imports(std::vector<uint32_t>(4097, 1))));
}
TEST(linkage_import_count_limit_is_global_across_distinct_modules)
{
    CHECK(parse_linkage(many_imports({65536, 65536})).imports().size() == 131072);
    CHECK(refused(many_imports({65536, 65536, 1})));
}
TEST(linkage_relocation_block_count_is_bounded_even_without_targets)
{
    auto make = [](uint32_t count)
    {
        auto b = data_image(count * 8);
        u32(b, 0x98 + 152, 4096);
        u32(b, 0x98 + 156, count * 8);
        for (uint32_t i = 0; i < count; ++i)
            u32(b, 512 + i * 8 + 4, 8);
        return b;
    };
    CHECK(parse_linkage(make(65536)).relocation_blocks() == 65536);
    CHECK(refused(make(65537)));
}
static Bytes many_relocations(uint32_t count)
{
    const uint32_t blocks = (count + 511) / 512, directory = blocks * 8 + ((count + 1) & ~1u) * 2;
    const uint32_t targets = (directory + 4095) & ~4095u;
    auto b = data_image(targets + count * 8);
    u32(b, 0x98 + 152, 4096);
    u32(b, 0x98 + 156, directory);
    uint32_t cursor = 0, remaining = count;
    for (uint32_t block = 0; block < blocks; ++block)
    {
        const auto n = (std::min)(remaining, 512u), size = 8 + ((n + 1) & ~1u) * 2;
        u32(b, 512 + cursor, 4096 + targets + block * 4096);
        u32(b, 512 + cursor + 4, size);
        for (uint32_t i = 0; i < n; ++i)
            u16(b, 512 + cursor + 8 + i * 2, static_cast<uint16_t>(0xa000 + i * 8));
        cursor += size;
        remaining -= n;
    }
    return b;
}
TEST(linkage_dir64_record_count_limit_prevents_unbounded_result_growth)
{
    CHECK(parse_linkage(many_relocations(262144)).relocations().size() == 262144);
    CHECK(refused(many_relocations(262145)));
}
TEST(linkage_seeded_mutations_remain_bounded_or_refused)
{
    auto seed = fixture();
    std::mt19937 random(1313231171);
    for (size_t i = 0; i < seed.size(); ++i)
    {
        auto b = seed;
        b.resize(i);
        try
        {
            auto table = parse_linkage(b);
            CHECK(table.imports().size() <= max_import_slots);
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
            auto table = parse_linkage(b);
            CHECK(table.relocations().size() <= max_relocations);
            CHECK(table.metadata_bytes() <= max_linkage_metadata);
        }
        catch (const Error &)
        {
        }
    }
}
int main() { return run_tests(); }
