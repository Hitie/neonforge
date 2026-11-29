#define NOMINMAX
#define NF_BUILD_BOOTSTRAP
#include "resource_model.hpp"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <neonforge/bootstrap.h>
#include <neonforge/jobs.h>
#include <thread>
#include <windows.h>

namespace
{
nf_str text(std::string_view value) { return {value.data(), value.size()}; }
bool same(nf_frame_route a, nf_frame_route b)
{
    return a.callback == b.callback && a.user == b.user;
}
struct Session
{
    std::thread::id thread = std::this_thread::get_id();
    nf_bootstrap_host host{};
    nf_frame_route original{}, ours{};
    std::string root, expected;
    const nf_api *core = nullptr;
    const nf_jobs_api *jobs = nullptr;
    nf_runtime *runtime = nullptr;
    nf_context context = 0;
    uint32_t state = NF_BOOTSTRAP_DETACHED, active = 0;
    bool route_active = false;
    uint64_t frames = 0, errors = 0;
    const char *error = "";
};
std::mutex registry_mutex;
std::map<nf_bootstrap_token, std::shared_ptr<Session>> sessions;
std::atomic<uint64_t> identities{1};
template <class F> nf_status guarded(nf_bootstrap_token token, F fn)
{
    std::shared_ptr<Session> session;
    try
    {
        {
            std::lock_guard lock(registry_mutex);
            auto found = sessions.find(token);
            if (found == sessions.end())
                return NF_E_HANDLE;
            if (found->second->thread != std::this_thread::get_id())
                return NF_E_THREAD;
            session = found->second;
        }
        return fn(*session);
    }
    catch (...)
    {
        if (session)
            session->error = "bootstrap operation failed";
        return NF_E_STATE;
    }
}
template <class F> nf_status host_call(F fn)
{
    try
    {
        auto status = fn();
        return status >= NF_OK && status <= NF_E_NOT_FOUND ? status : NF_E_CALLBACK;
    }
    catch (...)
    {
        return NF_E_CALLBACK;
    }
}
std::string image_hash()
{
    wchar_t path[32768];
    auto length = GetModuleFileNameW(nullptr, path, 32768);
    if (!length || length >= 32768)
        throw std::runtime_error("image identity unavailable");
    HANDLE handle = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        throw std::runtime_error("image read unavailable");
    struct Close
    {
        HANDLE handle;
        ~Close() { CloseHandle(handle); }
    } close{handle};
    LARGE_INTEGER size{};
    if (GetFileType(handle) != FILE_TYPE_DISK || !GetFileSizeEx(handle, &size) ||
        size.QuadPart <= 0 || size.QuadPart > 16 * 1048576)
        throw std::runtime_error("image file limit");
    std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
    size_t offset = 0;
    while (offset < bytes.size())
    {
        DWORD read = 0;
        if (!ReadFile(handle, bytes.data() + offset, static_cast<DWORD>(bytes.size() - offset),
                      &read, nullptr) ||
            !read)
            throw std::runtime_error("image read failed");
        offset += read;
    }
    return nf::resources::resource_digest(bytes);
}
nf_status copy(std::string_view value, char *out, uint64_t capacity, uint64_t *needed)
{
    if (!needed)
        return NF_E_ARGUMENT;
    *needed = value.size() + 1;
    if (!out || capacity < *needed)
        return NF_E_BUFFER;
    std::memcpy(out, value.data(), value.size());
    out[value.size()] = 0;
    return NF_OK;
}
nf_status NF_CALL identity(char *out, uint64_t capacity, uint64_t *needed)
{
    if (!needed)
        return NF_E_ARGUMENT;
    *needed = 65;
    if (!out || capacity < 65)
        return NF_E_BUFFER;
    try
    {
        return copy(image_hash(), out, capacity, needed);
    }
    catch (...)
    {
        return NF_E_IO;
    }
}
nf_status cleanup(Session &s)
{
    if (s.context)
    {
        auto status = s.core->context_close(s.runtime, s.context);
        if (status != NF_OK)
            return status;
        status = s.core->context_release(s.runtime, s.context);
        if (status != NF_OK)
            return status;
        s.context = 0;
    }
    if (s.runtime)
    {
        auto status = s.core->runtime_destroy(s.runtime);
        if (status != NF_OK)
            return status;
        s.runtime = nullptr;
    }
    return NF_OK;
}
nf_status read(Session &s, nf_frame_route &route)
{
    return host_call([&] { return s.host.read_route(s.host.user, &route); });
}
nf_status restore(Session &s)
{
    nf_frame_route current{};
    auto status = read(s, current);
    if (status != NF_OK)
        return status;
    if (same(current, s.original))
    {
        s.route_active = false;
        return NF_OK;
    }
    if (!same(current, s.ours))
        return NF_E_CONFLICT;
    status = host_call([&] { return s.host.exchange_route(s.host.user, &s.ours, &s.original); });
    if (status != NF_OK)
        return status;
    status = read(s, current);
    if (status != NF_OK)
        return status;
    if (!same(current, s.original))
        return NF_E_CONFLICT;
    s.route_active = false;
    return NF_OK;
}
nf_status NF_CALL frame(void *user, uint64_t value)
{
    auto token = static_cast<nf_bootstrap_token>(reinterpret_cast<uintptr_t>(user));
    return guarded(token,
                   [&](Session &s) -> nf_status
                   {
                       if (s.state != NF_BOOTSTRAP_ATTACHED || s.active)
                           return NF_E_STATE;
                       struct Active
                       {
                           uint32_t &value;
                           Active(uint32_t &v) : value(v) { ++value; }
                           ~Active() { --value; }
                       } active(s.active);
                       ++s.frames;
                       auto status =
                           host_call([&] { return s.original.callback(s.original.user, value); });
                       uint32_t ready = 0;
                       if (status == NF_OK)
                           status = host_call([&] { return s.host.ready(s.host.user, &ready); });
                       if (status == NF_OK && ready != 1)
                           status = NF_E_STATE;
                       nf_bootstrap_frame payload{sizeof(payload), 0, value};
                       uint32_t ran = 0;
                       if (status == NF_OK)
                           status =
                               s.core->event_emit(s.runtime, s.context, text("nf.bootstrap.frame"),
                                                  {&payload, sizeof(payload)});
                       if (status == NF_OK)
                           status = s.core->task_pump(s.runtime, 4096, &ran);
                       if (status == NF_OK)
                           status = s.jobs->pump(s.runtime, 4096, &ran);
                       if (status != NF_OK)
                       {
                           ++s.errors;
                           s.error = "frame callback or dispatch failed";
                       }
                       return status;
                   });
}
std::string checked(nf_str value, size_t maximum)
{
    if (!value.data || !value.size || value.size > maximum)
        throw std::invalid_argument("invalid span");
    std::string result(value.data, static_cast<size_t>(value.size));
    if (!nf::valid_utf8(result) || result.find('\0') != result.npos)
        throw std::invalid_argument("invalid text");
    return result;
}
nf_status NF_CALL create(const nf_bootstrap_options *options, const nf_bootstrap_host *host,
                         nf_bootstrap_token *out)
{
    if (out)
        *out = 0;
    if (!out || !options || !host || options->struct_size != sizeof(*options) ||
        options->reserved || host->struct_size != sizeof(*host))
        return NF_E_ARGUMENT;
    if (host->abi_version != NF_BOOTSTRAP_ABI_VERSION)
        return NF_E_ABI;
    if (!host->ready || !host->read_route || !host->exchange_route)
        return NF_E_ARGUMENT;
    try
    {
        auto s = std::make_shared<Session>();
        s->root = checked(options->data_root, 32760);
        s->expected = checked(options->expected_image_sha256, 64);
        if (s->expected.size() != 64 ||
            !std::all_of(s->expected.begin(), s->expected.end(),
                         [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }))
            return NF_E_ARGUMENT;
        s->host = *host;
        if (nf_get_api(1, sizeof(nf_api), &s->core) != NF_OK ||
            nf_get_jobs_api(1, sizeof(nf_jobs_api), &s->jobs) != NF_OK)
            return NF_E_ABI;
        auto token = identities.load();
        while (token && token < UINT64_MAX && !identities.compare_exchange_weak(token, token + 1))
        {
        }
        if (!token || token == UINT64_MAX)
            return NF_E_LIMIT;
        s->ours = {frame, reinterpret_cast<void *>(static_cast<uintptr_t>(token))};
        std::lock_guard lock(registry_mutex);
        if (sessions.size() >= 64)
            return NF_E_LIMIT;
        sessions.emplace(token, std::move(s));
        *out = token;
        return NF_OK;
    }
    catch (const std::invalid_argument &)
    {
        return NF_E_ARGUMENT;
    }
    catch (...)
    {
        return NF_E_STATE;
    }
}
nf_status NF_CALL start(nf_bootstrap_token token)
{
    return guarded(
        token,
        [&](Session &s) -> nf_status
        {
            if (s.state != NF_BOOTSTRAP_DETACHED)
                return NF_E_STATE;
            s.state = NF_BOOTSTRAP_STARTING;
            nf_status status = NF_OK;
            try
            {
                uint32_t ready = 0;
                status = host_call([&] { return s.host.ready(s.host.user, &ready); });
                if (status == NF_OK && ready != 1)
                    status = NF_E_STATE;
                if (status == NF_OK && image_hash() != s.expected)
                    status = NF_E_CONFLICT;
                if (status == NF_OK)
                    status = read(s, s.original);
                if (status == NF_OK && (!s.original.callback || s.original.callback == frame))
                    status = NF_E_CONFLICT;
                if (status == NF_OK)
                {
                    nf_runtime_options options{sizeof(options), 0, text(s.root)};
                    status = s.core->runtime_create(&options, &s.runtime);
                    if (status == NF_OK)
                        status = s.core->context_create(s.runtime, text("org.neonforge.bootstrap"),
                                                        &s.context);
                }
                if (status == NF_OK)
                {
                    s.route_active = true;
                    status = host_call(
                        [&] { return s.host.exchange_route(s.host.user, &s.original, &s.ours); });
                    nf_frame_route actual{};
                    auto observed = read(s, actual);
                    if (status == NF_OK && observed == NF_OK && same(actual, s.ours))
                    {
                        s.state = NF_BOOTSTRAP_ATTACHED;
                        s.error = "";
                        return NF_OK;
                    }
                    if (status == NF_OK)
                        status = observed == NF_OK ? NF_E_CONFLICT : observed;
                }
            }
            catch (...)
            {
                status = NF_E_IO;
            }
            if (s.route_active && restore(s) != NF_OK)
            {
                s.state = NF_BOOTSTRAP_BLOCKED;
                s.error = "installation rollback requires route repair";
                return NF_E_BUSY;
            }
            auto cleaned = cleanup(s);
            s.state = cleaned == NF_OK ? NF_BOOTSTRAP_DETACHED : NF_BOOTSTRAP_BLOCKED;
            s.error = "bootstrap start failed";
            return cleaned == NF_OK ? status : cleaned;
        });
}
nf_status NF_CALL stop(nf_bootstrap_token token)
{
    return guarded(token,
                   [&](Session &s) -> nf_status
                   {
                       if (s.active || s.state == NF_BOOTSTRAP_STARTING ||
                           s.state == NF_BOOTSTRAP_STOPPING)
                           return NF_E_BUSY;
                       if (s.state == NF_BOOTSTRAP_DETACHED)
                           return NF_OK;
                       s.state = NF_BOOTSTRAP_STOPPING;
                       if (s.route_active)
                       {
                           auto status = restore(s);
                           if (status != NF_OK)
                           {
                               s.state = NF_BOOTSTRAP_BLOCKED;
                               s.error = "route ownership or restoration is blocked";
                               return status;
                           }
                       }
                       auto status = cleanup(s);
                       s.state = status == NF_OK ? NF_BOOTSTRAP_DETACHED : NF_BOOTSTRAP_BLOCKED;
                       s.error = status == NF_OK ? "" : "core runtime cleanup is blocked";
                       return status;
                   });
}
nf_status NF_CALL info(nf_bootstrap_token token, nf_bootstrap_info *out)
{
    return guarded(token,
                   [&](Session &s) -> nf_status
                   {
                       if (!out || out->struct_size != sizeof(*out))
                           return NF_E_ARGUMENT;
                       *out = {
                           sizeof(*out), s.state,  s.route_active ? 1u : 0u, 0, s.frames, s.errors,
                           s.runtime,    s.context};
                       return NF_OK;
                   });
}
nf_status NF_CALL release(nf_bootstrap_token token)
{
    return guarded(token,
                   [&](Session &s) -> nf_status
                   {
                       if (s.active || s.state != NF_BOOTSTRAP_DETACHED || s.runtime ||
                           s.route_active)
                           return NF_E_BUSY;
                       std::lock_guard lock(registry_mutex);
                       sessions.erase(token);
                       return NF_OK;
                   });
}
nf_status NF_CALL last_error(nf_bootstrap_token token, char *out, uint64_t capacity,
                             uint64_t *needed)
{
    return guarded(token, [&](Session &s) { return copy(s.error, out, capacity, needed); });
}
} // namespace
extern "C" NF_BOOTSTRAP_EXPORT nf_status NF_CALL nf_get_bootstrap_api(uint32_t abi, uint32_t size,
                                                                      const nf_bootstrap_api **out)
{
    if (!out)
        return NF_E_ARGUMENT;
    *out = nullptr;
    if (abi != NF_BOOTSTRAP_ABI_VERSION || size != sizeof(nf_bootstrap_api))
        return NF_E_ABI;
    static const nf_bootstrap_api table{sizeof(nf_bootstrap_api),
                                        NF_BOOTSTRAP_ABI_VERSION,
                                        identity,
                                        create,
                                        start,
                                        stop,
                                        info,
                                        release,
                                        last_error};
    *out = &table;
    return NF_OK;
}
