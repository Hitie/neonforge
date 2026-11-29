#define NOMINMAX
#define _WIN32_WINNT 0x0A00
#include <Windows.h>

#include "image_file.hpp"
#include <algorithm>
#include <array>
#include <bcrypt.h>
#include <filesystem>
#include <memory>
#include <neonforge/image.hpp>

namespace nf::image
{
namespace
{
struct Close
{
    void operator()(void *p) const noexcept
    {
        if (p && p != INVALID_HANDLE_VALUE)
            CloseHandle(p);
    }
};
using Handle = std::unique_ptr<void, Close>;
bool reserved(std::wstring component)
{
    component.resize(component.find(L'.') == std::wstring::npos ? component.size()
                                                                : component.find(L'.'));
    while (!component.empty() && component.back() == L' ')
        component.pop_back();
    for (auto &c : component)
        if (c >= L'a' && c <= L'z')
            c -= L'a' - L'A';
    if (component == L"CON" || component == L"PRN" || component == L"AUX" || component == L"NUL" ||
        component == L"CONIN$" || component == L"CONOUT$" || component == L"CLOCK$")
        return true;
    if (component.size() != 4 ||
        (component.substr(0, 3) != L"COM" && component.substr(0, 3) != L"LPT"))
        return false;
    const auto c = component[3];
    return (c >= L'1' && c <= L'9') || c == L'\u00b9' || c == L'\u00b2' || c == L'\u00b3';
}
bool same_path(std::wstring_view a, std::wstring_view b)
{
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}
BY_HANDLE_FILE_INFORMATION state(HANDLE handle, const std::wstring &expected, bool directory,
                                 uint64_t limit = max_file_size)
{
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileType(handle) != FILE_TYPE_DISK || !GetFileInformationByHandle(handle, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        bool(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory ||
        (!directory && (info.nNumberOfLinks != 1 || info.nFileSizeHigh || !info.nFileSizeLow ||
                        info.nFileSizeLow > limit)))
        throw Error("image_file_identity");
    std::array<wchar_t, 1024> resolved{};
    auto size =
        GetFinalPathNameByHandleW(handle, resolved.data(), static_cast<DWORD>(resolved.size()),
                                  FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!size || size >= resolved.size() || size < 4 ||
        std::wstring_view(resolved.data(), 4) != L"\\\\?\\" ||
        !same_path(std::wstring_view(resolved.data() + 4, size - 4), expected))
        throw Error("image_file_path_changed");
    return info;
}
Handle open(const std::wstring &path, bool directory)
{
    Handle result(CreateFileW(
        path.c_str(), directory ? FILE_READ_ATTRIBUTES : GENERIC_READ,
        directory ? FILE_SHARE_READ | FILE_SHARE_WRITE : FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT |
            (directory ? FILE_FLAG_BACKUP_SEMANTICS : FILE_FLAG_SEQUENTIAL_SCAN),
        nullptr));
    if (result.get() == INVALID_HANDLE_VALUE)
        throw Error("image_file_open_refused");
    return result;
}
} // namespace

std::vector<uint8_t> read_file(const std::wstring &input, uint64_t limit)
{
    if (!limit || limit > max_file_size)
        throw Error("image_file_limit");
    if (input.empty() || input.size() > 240 || input.find(L'\0') != std::wstring::npos ||
        input.starts_with(L"\\\\") || input.starts_with(L"//"))
        throw Error("image_file_path");
    auto path = std::filesystem::path(input);
    if (path.has_root_name() && !path.is_absolute())
        throw Error("image_file_path");
    for (const auto &component : path.relative_path())
    {
        auto part = component.native();
        if (part.empty() || part == L"." || part == L".." || reserved(part) ||
            part.ends_with(L'.') || part.ends_with(L' ') ||
            part.find_first_of(L":*?\"<>|") != std::wstring::npos)
            throw Error("image_file_path");
        for (auto c : part)
            if (c < 32)
                throw Error("image_file_path");
    }
    std::array<wchar_t, 1024> full{};
    auto size =
        GetFullPathNameW(input.c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr);
    if (!size || size > 240 || size >= full.size())
        throw Error("image_file_path");
    path = std::filesystem::path(std::wstring(full.data(), size));
    const auto absolute = path.native(), root = path.root_path().native();
    if (root.size() != 3 || root[1] != L':' || root[2] != L'\\' ||
        GetDriveTypeW(root.c_str()) != DRIVE_FIXED || path.filename().empty())
        throw Error("image_file_path");
    std::vector<Handle> directories;
    auto current = path.root_path();
    directories.push_back(open(current.native(), true));
    (void)state(directories.back().get(), current.native(), true);
    for (const auto &part : path.parent_path().relative_path())
    {
        current /= part;
        directories.push_back(open(current.native(), true));
        (void)state(directories.back().get(), current.native(), true);
    }
    auto file = open(absolute, false);
    const auto before = state(file.get(), absolute, false, limit);
    std::vector<uint8_t> bytes(before.nFileSizeLow);
    size_t offset = 0;
    while (offset < bytes.size())
    {
        auto requested = static_cast<DWORD>((std::min)(size_t{65536}, bytes.size() - offset));
        DWORD count = 0;
        if (!ReadFile(file.get(), bytes.data() + offset, requested, &count, nullptr) ||
            count != requested)
            throw Error("image_file_read_changed");
        offset += count;
    }
    const auto after = state(file.get(), absolute, false, limit);
    if (before.dwVolumeSerialNumber != after.dwVolumeSerialNumber ||
        before.nFileIndexHigh != after.nFileIndexHigh ||
        before.nFileIndexLow != after.nFileIndexLow ||
        before.nFileSizeHigh != after.nFileSizeHigh || before.nFileSizeLow != after.nFileSizeLow ||
        CompareFileTime(&before.ftLastWriteTime, &after.ftLastWriteTime))
        throw Error("image_file_read_changed");
    return bytes;
}
std::string digest(std::span<const uint8_t> bytes)
{
    if (bytes.size() > max_file_size)
        throw Error("image_file_limit");
    std::array<unsigned char, 32> hash{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<unsigned char *>(bytes.data()),
                   static_cast<ULONG>(bytes.size()), hash.data(),
                   static_cast<ULONG>(hash.size())) < 0)
        throw Error("image_hash_failed");
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (auto value : hash)
    {
        result += hex[value >> 4];
        result += hex[value & 15];
    }
    return result;
}
} // namespace nf::image
