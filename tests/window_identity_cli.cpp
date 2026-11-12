#define NOMINMAX
#define _WIN32_WINNT 0x0A00
#include "window_file_identity.hpp"
#include <cwchar>
int wmain(int argc, wchar_t **argv)
{
    if (argc != 3 || wcslen(argv[2]) != 64)
        return 1;
    unsigned char hash[32]{};
    for (unsigned i = 0; i != 64; ++i)
    {
        wchar_t digit = argv[2][i];
        unsigned n = digit >= L'0' && digit <= L'9'   ? digit - L'0'
                     : digit >= L'a' && digit <= L'f' ? digit - L'a' + 10
                                                      : 16;
        if (n > 15)
            return 1;
        hash[i / 2] = static_cast<unsigned char>((hash[i / 2] << 4) | n);
    }
    OwnedHandle file;
    if (!hash_image(argv[1], hash, file))
        return 2;
    // Successful verification keeps the exact file unavailable for write/delete until loading.
    OwnedHandle writer(
        CreateFileW(argv[1], GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    return writer.value == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION ? 0
                                                                                             : 3;
}
