#include <cstring>
#include <iostream>
#include <neonforge/linkage.hpp>

// Original in-memory tables; no dependency or image code is loaded or executed.
int main()
{
    std::vector<uint8_t> b(1536);
    auto u16 = [&](size_t at, uint16_t n)
    {
        b.at(at) = static_cast<uint8_t>(n);
        b.at(at + 1) = static_cast<uint8_t>(n >> 8);
    };
    auto u32 = [&](size_t at, uint32_t n)
    {
        for (unsigned i = 0; i < 4; ++i)
            b.at(at + i) = static_cast<uint8_t>(n >> (8 * i));
    };
    auto u64 = [&](size_t at, uint64_t n)
    {
        for (unsigned i = 0; i < 8; ++i)
            b.at(at + i) = static_cast<uint8_t>(n >> (8 * i));
    };
    auto text = [&](size_t at, const char *s)
    { std::memcpy(b.data() + at, s, std::strlen(s) + 1); };
    u16(0, 0x5a4d);
    u32(60, 0x80);
    u32(0x80, 0x4550);
    u16(0x84, 0x8664);
    u16(0x86, 1);
    u16(0x94, 240);
    u16(0x96, 0x2022);
    constexpr size_t o = 0x98, s = o + 240;
    u16(o, 0x20b);
    u32(o + 32, 4096);
    u32(o + 36, 512);
    u32(o + 56, 8192);
    u32(o + 60, 512);
    u32(o + 108, 16);
    u32(o + 120, 4096);
    u32(o + 124, 40);
    u32(o + 152, 4288);
    u32(o + 156, 12);
    u32(o + 208, 4192);
    u32(o + 212, 16);
    u32(s + 8, 1024);
    u32(s + 12, 4096);
    u32(s + 16, 1024);
    u32(s + 20, 512);
    u32(s + 36, 0xc0000040);
    u32(512, 4160);
    u32(524, 4224);
    u32(528, 4192);
    u64(576, 4256);
    u64(608, 4256);
    text(640, "ORIGINAL.dll");
    u16(672, 7);
    text(674, "original_entry");
    u32(704, 4096);
    u32(708, 12);
    u16(712, 0xa100);
    try
    {
        const auto table = nf::image::parse_linkage(b);
        const auto *slot = table.import_at(4199), *missing = table.import_at(4200);
        if (table.modules().size() != 1 || table.imports().size() != 1 ||
            table.relocations().size() != 1 || !slot || missing || !table.relocation_at(4359) ||
            table.relocation_at(4360))
            return 1;
        std::cout << "{\"imports\":\"1\",\"relocations\":\"1\",\"exclusive_ends\":true,"
                     "\"imports_resolved\":false,\"relocations_applied\":false,"
                     "\"activation_authorized\":false,\"engine_adapter_ready\":false,\"game_"
                     "tested\":false}\n";
        return 0;
    }
    catch (const nf::image::Error &)
    {
        return 1;
    }
}
