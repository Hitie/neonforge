#include "test.hpp"
#include <cstring>
#include <limits>
#include <neonforge/image.hpp>
#include <random>
using namespace nf::image;
using Bytes = std::vector<uint8_t>;
static void u16(Bytes &b, size_t at, uint16_t n)
{
    b.at(at) = static_cast<uint8_t>(n);
    b.at(at + 1) = static_cast<uint8_t>(n >> 8);
}
static void u32(Bytes &b, size_t at, uint32_t n)
{
    for (unsigned i = 0; i != 4; ++i)
        b.at(at + i) = static_cast<uint8_t>(n >> (i * 8));
}
static void text(Bytes &b, size_t at, const char *s)
{
    std::memcpy(b.data() + at, s, std::strlen(s) + 1);
}
static Bytes original()
{
    Bytes b(0xa00);
    b[0] = 'M';
    b[1] = 'Z';
    u32(b, 60, 0x80);
    text(b, 0x80, "PE");
    u16(b, 0x84, 0x8664);
    u16(b, 0x86, 3);
    u16(b, 0x94, 240);
    u16(b, 0x96, 0x2022);
    const size_t o = 0x98, s = o + 240;
    u16(b, o, 0x20b);
    u32(b, o + 32, 0x1000);
    u32(b, o + 36, 0x200);
    u32(b, o + 56, 0x4000);
    u32(b, o + 60, 0x400);
    u32(b, o + 108, 16);
    u32(b, o + 112, 0x3000);
    u32(b, o + 116, 0x100);
    auto section =
        [&](size_t at, uint32_t va, uint32_t virt, uint32_t raw, uint32_t pos, uint32_t flags)
    {
        u32(b, at + 8, virt);
        u32(b, at + 12, va);
        u32(b, at + 16, raw);
        u32(b, at + 20, pos);
        u32(b, at + 36, flags);
    };
    section(s, 0x1000, 0x180, 0x200, 0x400, 0x60000020);
    section(s + 40, 0x2000, 0x400, 0x200, 0x600, 0xc0000040);
    section(s + 80, 0x3000, 0x200, 0x200, 0x800, 0x40000040);
    u32(b, 0x80c, 0x3050);
    u32(b, 0x810, 1);
    u32(b, 0x814, 3);
    u32(b, 0x818, 2);
    u32(b, 0x81c, 0x3060);
    u32(b, 0x820, 0x3070);
    u32(b, 0x824, 0x3078);
    text(b, 0x850, "original.dll");
    u32(b, 0x860, 0x1010);
    u32(b, 0x864, 0x1020);
    u32(b, 0x868, 0x3080);
    u32(b, 0x870, 0x30a0);
    u32(b, 0x874, 0x30b0);
    u16(b, 0x878, 2);
    u16(b, 0x87a, 0);
    text(b, 0x880, "ORIGINAL.Target");
    text(b, 0x8a0, "nf_forwarded");
    text(b, 0x8b0, "nf_original");
    return b;
}
static bool rejects(const Bytes &b)
{
    try
    {
        (void)parse(b);
        return false;
    }
    catch (const Error &)
    {
        return true;
    }
}
TEST(image_maps_code_data_headers_and_zero_fill)
{
    auto model = parse(original());
    CHECK(model.sections().size() == 3);
    CHECK(model.is_dll());
    CHECK(model.locate(0x1010, 16).file_offset == 0x410u);
    CHECK(model.locate(0x1010, 16).kind == RegionKind::code);
    CHECK(model.locate(0x2010, 16).kind == RegionKind::data);
    CHECK(model.locate(0x2200, 16).kind == RegionKind::zero_fill);
    CHECK(model.locate(0x21f0, 32).kind == RegionKind::mixed);
    CHECK(model.locate(0x20, 16).kind == RegionKind::headers);
    CHECK(model.code_span(0x1010, 16).file_offset == 0x410u);
}
TEST(image_export_names_ordinals_forwarders_and_case_are_explicit)
{
    auto model = parse(original());
    auto symbol = model.named("nf_original");
    CHECK(symbol && symbol->rva == 0x1010 && symbol->ordinal == 1);
    CHECK(!model.named("NF_original"));
    CHECK(model.ordinal(2)->rva == 0x1020);
    CHECK(model.named("nf_forwarded")->forwarder == "ORIGINAL.Target");
    CHECK(!model.ordinal(0));
    CHECK(!model.ordinal(4));
}
TEST(image_invalid_spans_never_become_file_offsets)
{
    auto model = parse(original());
    for (auto [rva, size] : std::vector<std::pair<uint32_t, uint32_t>>{
             {0x1180, 1}, {0x117f, 2}, {0x1800, 1}, {0x23ff, 2}, {0xffffffff, 2}, {0x1000, 0}})
    {
        bool failed = false;
        try
        {
            model.locate(rva, size);
        }
        catch (const Error &)
        {
            failed = true;
        }
        CHECK(failed);
    }
    for (auto rva : {0x20u, 0x2010u, 0x2200u, 0x21f0u})
    {
        bool failed = false;
        try
        {
            model.code_span(rva, 32);
        }
        catch (const Error &)
        {
            failed = true;
        }
        CHECK(failed);
    }
}
TEST(image_malformed_headers_alignments_and_overlaps_are_rejected)
{
    const size_t o = 0x98, s = o + 240;
    for (auto [at, value] : std::vector<std::pair<size_t, uint32_t>>{{60, 0xffffffff},
                                                                     {o + 32, 3},
                                                                     {o + 36, 3},
                                                                     {o + 56, 0x2000},
                                                                     {o + 60, 0x100},
                                                                     {s + 40 + 12, 0x1000},
                                                                     {s + 40 + 20, 0x400},
                                                                     {s + 16, 0xffffffff},
                                                                     {s + 20, 0x401},
                                                                     {s + 8, 0xffffffff}})
    {
        auto b = original();
        u32(b, at, value);
        CHECK(rejects(b));
    }
    auto b = original();
    u16(b, 0x84, 0x14c);
    CHECK(rejects(b));
    b = original();
    u16(b, 0x86, 97);
    CHECK(rejects(b));
    b = original();
    u32(b, o + 60, 0x200);
    CHECK(parse(b).header_size() == 0x200);
}
TEST(image_export_corruption_and_duplicate_names_are_rejected)
{
    for (auto [at, value] : std::vector<std::pair<size_t, uint32_t>>{{0x814, 65537},
                                                                     {0x818, 65537},
                                                                     {0x81c, 0xfffffffc},
                                                                     {0x820, 0x23ff},
                                                                     {0x824, 0x1180},
                                                                     {0x864, 0x5000},
                                                                     {0x870, 0x2200},
                                                                     {0x874, 0x30a0}})
    {
        auto b = original();
        u32(b, at, value);
        CHECK(rejects(b));
    }
    auto b = original();
    u16(b, 0x878, 3);
    CHECK(rejects(b));
    b = original();
    u32(b, 0x868, 0x30ff);
    b[0x8ff] = 'X';
    CHECK(rejects(b));
}
TEST(image_writable_executable_code_is_not_immutable_code_evidence)
{
    auto b = original();
    u32(b, 0x98 + 240 + 36, 0xe0000020);
    auto model = parse(b);
    CHECK(model.locate(0x1010, 16).kind == RegionKind::code);
    bool failed = false;
    try
    {
        model.code_span(0x1010, 16);
    }
    catch (const Error &)
    {
        failed = true;
    }
    CHECK(failed);
}
TEST(image_absent_exports_aliases_holes_and_data_exports_are_distinct)
{
    auto b = original();
    u32(b, 0x98 + 112, 0);
    u32(b, 0x98 + 116, 0);
    auto absent = parse(b);
    CHECK(absent.exports().empty());
    CHECK(!absent.named("nf_original"));
    b = original();
    u16(b, 0x878, 0);
    u32(b, 0x864, 0);
    auto aliases = parse(b);
    CHECK(aliases.named("nf_original") == aliases.named("nf_forwarded"));
    CHECK(!aliases.ordinal(2));
    b = original();
    u32(b, 0x860, 0x2200);
    auto data = parse(b);
    CHECK(data.named("nf_original")->rva == 0x2200);
    CHECK(data.locate(0x2200, 1).kind == RegionKind::zero_fill);
    b = original();
    u32(b, 0x810, 0xfffffffd);
    CHECK(parse(b).ordinal(0xffffffff));
    u32(b, 0x810, 0xfffffffe);
    CHECK(rejects(b));
}
TEST(image_export_tables_and_bounded_forwarders_cannot_alias_or_overflow)
{
    auto b = original();
    u32(b, 0x820, 0x3060);
    CHECK(rejects(b));
    b = original();
    u32(b, 0x81c, 0x3000);
    CHECK(rejects(b));
    b = original();
    text(b, 0x880, "ORIGINAL.#65536");
    CHECK(rejects(b));
    b = original();
    text(b, 0x880, "ORIGINAL.#9");
    CHECK(parse(b).named("nf_forwarded")->forwarder == "ORIGINAL.#9");
    b = original();
    text(b, 0x880, "NoSeparator");
    CHECK(rejects(b));
    b = original();
    text(b, 0x880, "ORIGINAL.");
    CHECK(rejects(b));
    b = original();
    b[0x8a0] = 0x80;
    CHECK(rejects(b));
}
TEST(image_uninitialized_sections_and_zero_virtual_size_preserve_limits)
{
    auto b = original();
    const size_t s = 0x98 + 240;
    u32(b, s + 8, 0);
    auto raw = parse(b);
    CHECK(raw.locate(0x11ff, 1).file_offset == 0x5ffu);
    b = original();
    u32(b, s + 40 + 16, 0);
    u32(b, s + 40 + 20, 0);
    auto zero = parse(b);
    CHECK(zero.locate(0x2000, 0x400).kind == RegionKind::zero_fill);
    CHECK(!zero.locate(0x2000, 0x400).file_offset);
}
TEST(image_metadata_owns_export_strings_after_input_changes)
{
    auto b = original();
    auto model = parse(b);
    b.assign(1, 0);
    CHECK(model.named("nf_original")->rva == 0x1010);
    CHECK(model.named("nf_forwarded")->forwarder == "ORIGINAL.Target");
    auto copy = model;
    CHECK(copy.named("nf_forwarded")->ordinal == 3);
}
TEST(image_low_alignment_requires_matching_file_and_virtual_offsets)
{
    auto b = original();
    u16(b, 0x86, 1);
    u32(b, 0x98 + 32, 0x200);
    u32(b, 0x98 + 56, 0x600);
    u32(b, 0x98 + 108, 0);
    u32(b, 0x98 + 240 + 12, 0x400);
    CHECK(parse(b).code_span(0x410, 16).file_offset == 0x410u);
    u32(b, 0x98 + 240 + 20, 0x600);
    CHECK(rejects(b));
}
TEST(image_seeded_mutations_return_only_bounded_metadata_or_errors)
{
    auto seed = original();
    std::mt19937 random(1313231171);
    for (size_t i = 0; i < seed.size(); ++i)
    {
        auto b = seed;
        b.erase(b.begin() + i);
        try
        {
            auto m = parse(b);
            CHECK(m.sections().size() <= 96);
            CHECK(m.exports().size() <= 65536);
        }
        catch (const Error &)
        {
        }
    }
    for (unsigned i = 0; i < 2000; ++i)
    {
        auto b = seed;
        b[random() % b.size()] = static_cast<uint8_t>(random());
        try
        {
            auto m = parse(b);
            CHECK(m.named_count() <= 65536);
        }
        catch (const Error &)
        {
        }
    }
}
int main() { return run_tests(); }
