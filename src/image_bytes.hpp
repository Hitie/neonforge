#pragma once
#include <neonforge/image.hpp>

namespace nf::image::detail
{
struct Reader
{
    std::span<const uint8_t> bytes;
    void require(uint64_t at, uint64_t size) const
    {
        if (at > bytes.size() || size > bytes.size() - at)
            throw Error("image_truncated");
    }
    uint8_t u8(uint64_t at) const
    {
        require(at, 1);
        return bytes[static_cast<size_t>(at)];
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
    uint64_t u64(uint64_t at) const
    {
        require(at, 8);
        return uint64_t{u32(at)} | (uint64_t{u32(at + 4)} << 32);
    }
};
} // namespace nf::image::detail
