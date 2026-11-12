#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace nf::image
{
std::vector<uint8_t> read_file(const std::wstring &path);
std::string digest(const std::vector<uint8_t> &bytes);
} // namespace nf::image
