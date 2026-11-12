#pragma once
#include <cstdint>
#include <neonforge/image.hpp>
#include <string>
#include <vector>

namespace nf::image
{
std::vector<uint8_t> read_file(const std::wstring &path, uint64_t limit = max_file_size);
std::string digest(std::span<const uint8_t> bytes);
} // namespace nf::image
