#include <cstdint>
#include <cstdio>
#include <string>
#include <windows.h>
static unsigned delivered;
static UINT wake;
LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM w, LPARAM l)
{
    if ((message == WM_APP + 10 || message == wake) && w == 0x12345678 && l == 0x23456789)
    {
        ++delivered;
        return 0;
    }
    if (message == WM_APP + 11)
        return delivered;
    if (message == WM_APP + 12)
        return (GetModuleHandleW(L"NeonForge.Core.dll") ? 1 : 0) |
               (GetModuleHandleW(L"NeonForge.Window.dll") ? 2 : 0);
    if (message == WM_DESTROY)
    {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}
int wmain(int argc, wchar_t **argv)
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (argc != 2)
        return 2;
    auto instance = GetModuleHandleW(nullptr);
    wake = RegisterWindowMessageW(L"NeonForge.WindowBridge.v2");
    if (!wake)
        return 1;
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.lpfnWndProc = window_proc;
    cls.lpszClassName = L"NeonForge.WindowSmoke.Host";
    if (!RegisterClassW(&cls))
        return 1;
    HWND window =
        CreateWindowExW(0, cls.lpszClassName, L"Original window fixture", WS_OVERLAPPEDWINDOW, 0, 0,
                        320, 200, nullptr, nullptr, instance, nullptr);
    if (!window)
        return 1;
    auto file = CreateFileW(argv[1], GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return 1;
    char text[256];
    int count = sprintf_s(text, "{\"pid\":%lu,\"tid\":%lu,\"window\":%llu}", GetCurrentProcessId(),
                          GetCurrentThreadId(),
                          static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(window)));
    DWORD written = 0;
    bool ok = count > 0 && WriteFile(file, text, count, &written, nullptr) &&
              written == static_cast<DWORD>(count);
    CloseHandle(file);
    if (!ok)
        return 1;
    MSG message{};
    BOOL received;
    while ((received = GetMessageW(&message, nullptr, 0, 0)) > 0)
    {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return received == 0 ? 0 : 1;
}
