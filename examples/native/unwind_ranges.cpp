#include <iostream>
#include <neonforge/unwind.hpp>

// Original in-memory metadata fixture. The example never executes its image bytes.
int main()
{
    std::vector<uint8_t> bytes(1536);
    auto u16 = [&](size_t at, uint16_t n)
    {
        bytes.at(at) = static_cast<uint8_t>(n);
        bytes.at(at + 1) = static_cast<uint8_t>(n >> 8);
    };
    auto u32 = [&](size_t at, uint32_t n)
    {
        for (unsigned i = 0; i < 4; ++i)
            bytes.at(at + i) = static_cast<uint8_t>(n >> (8 * i));
    };
    u16(0, 0x5a4d);
    u32(60, 0x80);
    u32(0x80, 0x4550);
    u16(0x84, 0x8664);
    u16(0x86, 2);
    u16(0x94, 240);
    u16(0x96, 0x22);
    constexpr size_t o = 0x98, s = o + 240;
    u16(o, 0x20b);
    u32(o + 32, 4096);
    u32(o + 36, 512);
    u32(o + 56, 12288);
    u32(o + 60, 512);
    u32(o + 108, 16);
    u32(o + 136, 8192);
    u32(o + 140, 12);
    u32(s + 8, 64);
    u32(s + 12, 4096);
    u32(s + 16, 512);
    u32(s + 20, 512);
    u32(s + 36, 0x60000020);
    u32(s + 48, 512);
    u32(s + 52, 8192);
    u32(s + 56, 512);
    u32(s + 60, 1024);
    u32(s + 76, 0x40000040);
    u32(1024, 4096);
    u32(1028, 4128);
    u32(1032, 8224);
    bytes[1056] = 1;
    bytes[1057] = 4;
    bytes[1058] = 1;
    bytes[1060] = 4;
    bytes[1061] = 0x32;
    try
    {
        const auto table = nf::image::parse_unwind(bytes);
        const auto *entry = table.function_at(4112);
        if (!entry || entry->begin_rva != 4096 || entry->end_rva != 4128 || table.function_at(4128))
            return 1;
        std::cout
            << "{\"declared_begin\":\"4096\",\"declared_end\":\"4128\",\"exclusive_end\":true,"
               "\"activation_authorized\":false,\"engine_adapter_ready\":false,\"game_tested\":"
               "false}\n";
        return 0;
    }
    catch (const nf::image::Error &)
    {
        return 1;
    }
}
