#pragma once
#include <cstdint>
#include <windows.h>
struct WindowConfig
{
    DWORD magic, version, size, pid, tid, controller_pid, reserved;
    uint64_t cookie, window, controller_started;
    unsigned char image_hash[32], core_hash[32];
    wchar_t image_path[1024], data_root[1024];
};
struct WindowControl
{
    WindowConfig config;
    volatile LONG command, pending, state, error;
    volatile LONG bootstrap_resident, core_loaded, runtime_alive, owned;
    DWORD owner_tid, core_major, core_minor, core_patch;
    volatile LONGLONG request_id, completed_id, callbacks, answer;
};
inline constexpr DWORD window_magic = 0x4e465750;
inline constexpr wchar_t window_message[] = L"NeonForge.WindowBridge.v2";
static_assert(sizeof(WindowConfig) == 4216);
static_assert(sizeof(WindowControl) == 4296);
