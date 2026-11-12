#pragma once
#include <Windows.h>

#include <array>
#include <bcrypt.h>
#include <climits>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>

struct OwnedHandle
{
    HANDLE value = nullptr;
    OwnedHandle() = default;
    explicit OwnedHandle(HANDLE handle) : value(handle) {}
    ~OwnedHandle() { reset(); }
    OwnedHandle(const OwnedHandle &) = delete;
    OwnedHandle &operator=(const OwnedHandle &) = delete;
    void reset(HANDLE handle = nullptr)
    {
        if (value && value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
        value = handle;
    }
};
inline bool same_path(const std::wstring &a, const std::wstring &b)
{
    return a.size() <= INT_MAX && b.size() <= INT_MAX &&
           CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}
inline std::wstring module_path(HMODULE module)
{
    std::wstring result(32768, L'\0');
    auto size = GetModuleFileNameW(module, result.data(), static_cast<DWORD>(result.size()));
    if (!size || size >= result.size())
        return {};
    result.resize(size);
    return result;
}
inline bool hash_image(const std::wstring &path, const unsigned char (&expected)[32],
                       OwnedHandle &file)
{
    auto p = std::filesystem::path(path);
    if (path.empty() || path.size() > 32700 || !p.is_absolute() || !p.has_root_name() ||
        path.starts_with(L"\\\\") || p.lexically_normal().native() != path)
        return false;
    file.reset(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (file.value == INVALID_HANDLE_VALUE)
        return false;
    BY_HANDLE_FILE_INFORMATION before{}, after{};
    if (!GetFileInformationByHandle(file.value, &before) ||
        (before.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        before.nNumberOfLinks != 1 || before.nFileSizeHigh || !before.nFileSizeLow ||
        before.nFileSizeLow > 512u * 1024u * 1024u)
        return false;
    std::wstring resolved(32768, L'\0');
    auto size =
        GetFinalPathNameByHandleW(file.value, resolved.data(), static_cast<DWORD>(resolved.size()),
                                  FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!size || size >= resolved.size())
        return false;
    resolved.resize(size);
    if (!resolved.starts_with(L"\\\\?\\") || !same_path(resolved.substr(4), path))
        return false;
    IMAGE_DOS_HEADER dos{};
    DWORD read = 0;
    if (!ReadFile(file.value, &dos, sizeof(dos), &read, nullptr) || read != sizeof(dos) ||
        dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < sizeof(dos) ||
        static_cast<uint64_t>(dos.e_lfanew) + sizeof(IMAGE_NT_HEADERS64) > before.nFileSizeLow)
        return false;
    LARGE_INTEGER offset{};
    offset.QuadPart = dos.e_lfanew;
    IMAGE_NT_HEADERS64 pe{};
    if (!SetFilePointerEx(file.value, offset, nullptr, FILE_BEGIN) ||
        !ReadFile(file.value, &pe, sizeof(pe), &read, nullptr) || read != sizeof(pe) ||
        pe.Signature != IMAGE_NT_SIGNATURE || pe.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        pe.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC)
        return false;
    offset.QuadPart = 0;
    if (!SetFilePointerEx(file.value, offset, nullptr, FILE_BEGIN))
        return false;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash, nullptr, 0, nullptr, 0, 0) < 0)
        return false;
    std::array<unsigned char, 65536> buffer{};
    std::array<unsigned char, 32> actual{};
    uint64_t total = 0;
    bool ok = true;
    for (;;)
    {
        if (!ReadFile(file.value, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr))
        {
            ok = false;
            break;
        }
        if (!read)
            break;
        total += read;
        if (total > before.nFileSizeLow || BCryptHashData(hash, buffer.data(), read, 0) < 0)
        {
            ok = false;
            break;
        }
    }
    ok = ok && total == before.nFileSizeLow && BCryptFinishHash(hash, actual.data(), 32, 0) >= 0;
    BCryptDestroyHash(hash);
    return ok && std::memcmp(actual.data(), expected, 32) == 0 &&
           GetFileInformationByHandle(file.value, &after) &&
           before.dwVolumeSerialNumber == after.dwVolumeSerialNumber &&
           before.nFileIndexHigh == after.nFileIndexHigh &&
           before.nFileIndexLow == after.nFileIndexLow &&
           before.nFileSizeHigh == after.nFileSizeHigh &&
           before.nFileSizeLow == after.nFileSizeLow &&
           before.nNumberOfLinks == after.nNumberOfLinks &&
           CompareFileTime(&before.ftLastWriteTime, &after.ftLastWriteTime) == 0;
}
