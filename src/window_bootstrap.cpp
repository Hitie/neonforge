#define NOMINMAX
#define _WIN32_WINNT 0x0A00
#include "window_file_identity.hpp"
#include "window_protocol.hpp"
#include <aclapi.h>
#include <neonforge/typed.h>
#include <vector>

static HMODULE self_module, core_module;
static WindowControl *control;
static WindowConfig config;
static HANDLE mapping, controller;
static const nf_api *api;
static const nf_typed_api *typed;
static nf_runtime *runtime;
static nf_context context;
static bool context_closed;
static UINT wake_message;
static UINT_PTR timer;
static SRWLOCK lock = SRWLOCK_INIT;
static LONGLONG last_sequence;

static nf_str text(std::string_view value) { return {value.data(), value.size()}; }
static void NF_CALL counted(nf_context, void *) { InterlockedIncrement64(&control->callbacks); }
static nf_status NF_CALL echo(nf_context, nf_context, const nf_value *in, uint32_t, nf_value *out,
                              void *)
{
    *out = in[0];
    return NF_OK;
}
static void release_control()
{
    if (controller)
        CloseHandle(controller);
    controller = nullptr;
    if (control)
        UnmapViewOfFile(control);
    control = nullptr;
    if (mapping)
        CloseHandle(mapping);
    mapping = nullptr;
    config = {};
    last_sequence = 0;
}
static std::vector<unsigned char> token_user(HANDLE process)
{
    OwnedHandle token;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token.value))
        return {};
    DWORD needed = 0;
    GetTokenInformation(token.value, TokenUser, nullptr, 0, &needed);
    if (!needed || needed > 65536)
        return {};
    std::vector<unsigned char> bytes(needed);
    if (!GetTokenInformation(token.value, TokenUser, bytes.data(), needed, &needed))
        return {};
    return bytes;
}
static bool validate_controller()
{
    controller =
        OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, config.controller_pid);
    if (!controller || WaitForSingleObject(controller, 0) != WAIT_TIMEOUT)
        return false;
    FILETIME start{}, exit{}, kernel{}, user{};
    if (!GetProcessTimes(controller, &start, &exit, &kernel, &user) ||
        ((static_cast<uint64_t>(start.dwHighDateTime) << 32) | start.dwLowDateTime) !=
            config.controller_started)
        return false;
    DWORD a = 0, b = 0;
    if (!ProcessIdToSessionId(config.controller_pid, &a) ||
        !ProcessIdToSessionId(GetCurrentProcessId(), &b) || a != b)
        return false;
    auto ours = token_user(GetCurrentProcess()), theirs = token_user(controller);
    if (ours.empty() || theirs.empty() ||
        !EqualSid(reinterpret_cast<TOKEN_USER *>(ours.data())->User.Sid,
                  reinterpret_cast<TOKEN_USER *>(theirs.data())->User.Sid))
        return false;
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR security = nullptr;
    DWORD result = GetSecurityInfo(mapping, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &owner,
                                   nullptr, nullptr, nullptr, &security);
    bool ok = result == ERROR_SUCCESS && owner &&
              EqualSid(owner, reinterpret_cast<TOKEN_USER *>(ours.data())->User.Sid);
    if (security)
        LocalFree(security);
    return ok;
}
static bool stop()
{
    // Failed cleanup retains the Core module and all remaining ownership for a later stop.
    if (context)
    {
        if (!context_closed && api->context_close(runtime, context) != NF_OK)
            return false;
        context_closed = true;
        if (api->context_release(runtime, context) != NF_OK)
            return false;
        context = 0;
        context_closed = false;
    }
    if (runtime)
    {
        nf_stats stats{};
        stats.struct_size = sizeof(stats);
        nf_typed_stats ts{};
        ts.struct_size = sizeof(ts);
        if (api->stats(runtime, &stats) != NF_OK || (typed && typed->stats(runtime, &ts) != NF_OK))
            return false;
        auto owned = stats.contexts + stats.subscriptions + stats.queued_tasks + stats.services +
                     stats.leases + ts.functions + ts.results;
        InterlockedExchange(&control->owned, static_cast<LONG>(owned));
        if (owned || ts.retained_payload_bytes || api->runtime_destroy(runtime) != NF_OK)
            return false;
        runtime = nullptr;
    }
    InterlockedExchange(&control->runtime_alive, 0);
    api = nullptr;
    typed = nullptr;
    if (core_module && !FreeLibrary(core_module))
        return false;
    core_module = nullptr;
    InterlockedExchange(&control->core_loaded, 0);
    InterlockedExchange(&control->owned, 0);
    if (timer && !KillTimer(nullptr, timer))
        return false;
    timer = 0;
    return true;
}
static void CALLBACK watch_controller(HWND, UINT, UINT_PTR id, DWORD)
{
    if (!TryAcquireSRWLockExclusive(&lock))
        return;
    if (control && timer == id && controller && WaitForSingleObject(controller, 0) == WAIT_OBJECT_0)
    {
        if (stop())
        {
            InterlockedExchange(&control->error, 10);
            InterlockedExchange(&control->pending, 0);
            InterlockedExchange(&control->state, 4);
            release_control();
        }
        else
            InterlockedExchange(&control->state, -2);
    }
    ReleaseSRWLockExclusive(&lock);
}
static LONG start()
{
    if (config.reserved || !validate_controller())
        return 1;
    auto image = module_path(nullptr);
    auto image_end = std::wmemchr(config.image_path, 0, 1024);
    auto root_end = std::wmemchr(config.data_root, 0, 1024);
    if (!image_end || !root_end || root_end == config.data_root)
        return 1;
    if (!same_path(image, config.image_path) ||
        !same_path(std::filesystem::path(image).filename().native(), L"nf_window_host.exe"))
        return 2;
    DWORD pid = 0;
    if (GetWindowThreadProcessId(reinterpret_cast<HWND>(config.window), &pid) != config.tid ||
        pid != config.pid)
        return 2;
    wchar_t cls[128]{};
    if (!GetClassNameW(reinterpret_cast<HWND>(config.window), cls, 128) ||
        wcscmp(cls, L"NeonForge.WindowSmoke.Host"))
        return 2;
    OwnedHandle image_file, core_file;
    if (!hash_image(image, config.image_hash, image_file))
        return 2;
    auto own = module_path(self_module);
    if (own.empty())
        return 3;
    auto core_path = (std::filesystem::path(own).parent_path() / L"NeonForge.Core.dll").native();
    if (!hash_image(core_path, config.core_hash, core_file))
        return 3;
    if (GetModuleHandleW(L"NeonForge.Core.dll"))
        return 3;
    HMODULE pinned = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(&start), &pinned))
        return 3;
    InterlockedExchange(&control->bootstrap_resident, 1);
    auto data_path = std::filesystem::path(config.data_root);
    if (!data_path.is_absolute() || data_path.lexically_normal() != data_path ||
        data_path.native().starts_with(L"\\\\"))
        return 1;
    std::wstring root(config.data_root);
    int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, root.data(),
                                     static_cast<int>(root.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0)
        return 1;
    std::string utf8(length, 0);
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, root.data(),
                             static_cast<int>(root.size()), utf8.data(), length, nullptr, nullptr))
        return 1;
    timer = SetTimer(nullptr, 0, 50, watch_controller);
    if (!timer)
        return 5;
    core_module = LoadLibraryExW(core_path.c_str(), nullptr,
                                 LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!core_module)
        return 3;
    InterlockedExchange(&control->core_loaded, 1);
    if (!same_path(module_path(core_module), core_path))
        return 3;
    using Get = nf_status(NF_CALL *)(uint32_t, uint32_t, const nf_api **);
    using GetTyped = nf_status(NF_CALL *)(uint32_t, uint32_t, const nf_typed_api **);
    auto get = reinterpret_cast<Get>(GetProcAddress(core_module, "nf_get_api"));
    auto get_typed = reinterpret_cast<GetTyped>(GetProcAddress(core_module, "nf_get_typed_api"));
    if (!get || get(1, sizeof(nf_api), &api) != NF_OK || !api ||
        api->struct_size < sizeof(nf_api) || api->abi_version != 1 || !get_typed ||
        get_typed(1, sizeof(nf_typed_api), &typed) != NF_OK || !typed ||
        typed->struct_size < sizeof(nf_typed_api) || typed->abi_version != 1)
        return 4;
    if (!api->runtime_create || !api->runtime_destroy || !api->context_create ||
        !api->context_close || !api->context_release || !api->stats || !api->task_enqueue ||
        !api->task_pump || !typed->function_register || !typed->function_invoke ||
        !typed->result_read || !typed->result_release || !typed->stats)
        return 4;
    nf_runtime_options options{sizeof(options), 0, text(utf8)};
    if (api->runtime_create(&options, &runtime) != NF_OK)
        return 5;
    InterlockedExchange(&control->runtime_alive, 1);
    if (api->context_create(runtime, text("org.neonforge.window.smoke"), &context) != NF_OK)
        return 5;
    InterlockedExchange(&control->owned, 1);
    uint32_t kind = NF_VALUE_I64;
    nf_signature signature{sizeof(signature), kind, 1, 0, &kind};
    nf_token fn = 0, result = 0;
    if (typed->function_register(runtime, context, text("window.smoke.echo"), &signature, echo,
                                 nullptr, &fn) != NF_OK)
        return 5;
    nf_value input{};
    input.struct_size = sizeof(input);
    input.kind = kind;
    input.as.i64 = 42;
    if (typed->function_invoke(runtime, context, fn, &input, 1, &result) != NF_OK)
        return 5;
    nf_value out{};
    out.struct_size = sizeof(out);
    uint64_t needed = 99;
    bool ok = typed->result_read(runtime, context, result, &out, nullptr, 0, &needed) == NF_OK &&
              out.kind == kind && out.as.i64 == 42;
    if (typed->result_release(runtime, context, result) != NF_OK || !ok)
        return 5;
    control->core_major = api->version_major;
    control->core_minor = api->version_minor;
    control->core_patch = api->version_patch;
    control->owner_tid = GetCurrentThreadId();
    InterlockedExchange64(&control->callbacks, 0);
    InterlockedExchange64(&control->answer, 42);
    nf_stats stats{};
    stats.struct_size = sizeof(stats);
    nf_typed_stats ts{};
    ts.struct_size = sizeof(ts);
    if (api->stats(runtime, &stats) != NF_OK || typed->stats(runtime, &ts) != NF_OK)
        return 5;
    InterlockedExchange(&control->owned,
                        static_cast<LONG>(stats.contexts + stats.subscriptions +
                                          stats.queued_tasks + stats.services + stats.leases +
                                          ts.functions + ts.results));
    return 0;
}
extern "C" __declspec(dllexport) LRESULT CALLBACK nf_window_hook(int code, WPARAM w, LPARAM l)
{
    if (code < 0 || w != PM_REMOVE || !l)
        return CallNextHookEx(nullptr, code, w, l);
    auto message = reinterpret_cast<MSG *>(l);
    if (!TryAcquireSRWLockExclusive(&lock))
        return CallNextHookEx(nullptr, code, w, l);
    bool handled = false, terminal = false;
    try
    {
        if (!wake_message)
            wake_message = RegisterWindowMessageW(window_message);
        if (wake_message && message->message == wake_message && !message->hwnd)
        {
            if (!control)
            {
                auto name =
                    L"Local\\NeonForge.WindowBridge." + std::to_wstring(GetCurrentProcessId());
                mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name.c_str());
                if (mapping)
                    control = static_cast<WindowControl *>(
                        MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(WindowControl)));
                if (control)
                    config = control->config;
                if (!control || config.magic != window_magic || config.version != 2 ||
                    config.size != sizeof(WindowControl) || config.pid != GetCurrentProcessId() ||
                    config.tid != GetCurrentThreadId() || !config.cookie)
                    release_control();
            }
            if (control && config.pid == GetCurrentProcessId() &&
                config.tid == GetCurrentThreadId() && config.cookie == message->wParam &&
                message->lParam > 0 && message->lParam > last_sequence &&
                message->lParam > InterlockedCompareExchange64(&control->completed_id, 0, 0) &&
                InterlockedCompareExchange64(&control->request_id, 0, 0) == message->lParam &&
                InterlockedCompareExchange(&control->pending, 2, 1) == 1)
            {
                handled = true;
                last_sequence = message->lParam;
                LONG error = 0;
                LONG command = InterlockedCompareExchange(&control->command, 0, 0);
                if (InterlockedCompareExchange(&control->state, 0, 0) == -2 && command != 3)
                    error = 7;
                else if (std::memcmp(&config, &control->config, sizeof(config)))
                {
                    error = 6;
                    terminal = true;
                }
                else if (command == 1)
                {
                    if (runtime)
                        error = 7;
                    else
                    {
                        error = start();
                        terminal = error != 0;
                        if (!error)
                            InterlockedExchange(&control->state, 1);
                    }
                }
                else if (command == 2 && runtime)
                {
                    nf_token task = 0;
                    uint32_t ran = 0;
                    if (api->task_enqueue(runtime, context, counted, nullptr, &task) != NF_OK ||
                        api->task_pump(runtime, 32, &ran) != NF_OK || ran != 1)
                    {
                        error = 5;
                        terminal = true;
                    }
                }
                else if (command == 3)
                    terminal = true;
                else
                    error = 8;
                if (terminal)
                {
                    if (stop())
                        InterlockedExchange(&control->state, error ? -1 : 3);
                    else
                    {
                        InterlockedExchange(&control->state, -2);
                        terminal = false;
                    }
                }
                InterlockedExchange(&control->error, error);
                InterlockedExchange64(&control->completed_id, message->lParam);
                InterlockedExchange(&control->pending, 0);
                if (terminal)
                    release_control();
            }
            // Invalid or unused requests must not keep a stale object name alive.
            if (control && !runtime && !core_module && !timer)
                release_control();
        }
    }
    catch (...)
    {
        if (control)
        {
            InterlockedExchange(&control->error, 9);
            bool stopped = stop();
            InterlockedExchange(&control->state, stopped ? -1 : -2);
            InterlockedExchange64(&control->completed_id, message->lParam);
            InterlockedExchange(&control->pending, 0);
            if (stopped)
                release_control();
            handled = true;
        }
    }
    ReleaseSRWLockExclusive(&lock);
    if (handled)
    {
        message->message = WM_NULL;
        message->wParam = message->lParam = 0;
    }
    return CallNextHookEx(nullptr, code, w, l);
}
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        self_module = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}
