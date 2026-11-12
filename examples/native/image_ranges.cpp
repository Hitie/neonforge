#include <iostream>
#include <neonforge/image.hpp>
#include <vector>

// Original minimal PE fixture: the example never opens or loads a file.
int main()
{
    std::vector<uint8_t> bytes(1024);
    auto u16 = [&](size_t at, uint16_t n)
    {
        bytes.at(at) = static_cast<uint8_t>(n);
        bytes.at(at + 1) = static_cast<uint8_t>(n >> 8);
    };
    auto u32 = [&](size_t at, uint32_t n)
    {
        for (unsigned i = 0; i < 4; ++i)
            bytes.at(at + i) = static_cast<uint8_t>(n >> (i * 8));
    };
    u16(0, 0x5a4d);
    u32(60, 0x80);
    u32(0x80, 0x4550);
    u16(0x84, 0x8664);
    u16(0x86, 1);
    u16(0x94, 240);
    u16(0x96, 0x22);
    constexpr size_t optional = 0x98, section = optional + 240;
    u16(optional, 0x20b);
    u32(optional + 32, 4096);
    u32(optional + 36, 512);
    u32(optional + 56, 8192);
    u32(optional + 60, 512);
    u32(section + 8, 16);
    u32(section + 12, 4096);
    u32(section + 16, 512);
    u32(section + 20, 512);
    u32(section + 36, 0x60000020);
    try
    {
        const auto model = nf::image::parse(bytes);
        auto code = model.code_span(4096, 16);
        bool padding_refused = false;
        try
        {
            (void)model.locate(4112, 1);
        }
        catch (const nf::image::Error &)
        {
            padding_refused = true;
        }
        if (!code.file_offset || *code.file_offset != 512 || !padding_refused)
            return 1;
        std::cout << "{\"file_offset\":\"512\",\"bytes\":\"16\",\"padding_refused\":true,"
                     "\"activation_authorized\":false,\"engine_adapter_ready\":false,\"game_"
                     "tested\":false}\n";
        return 0;
    }
    catch (const nf::image::Error &)
    {
        return 1;
    }
}
