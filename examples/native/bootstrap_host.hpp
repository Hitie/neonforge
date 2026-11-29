#pragma once
#include <filesystem>
#include <neonforge/bootstrap.h>
#include <stdexcept>
#include <windows.h>

namespace nf_example
{
inline std::filesystem::path executable_directory()
{
    wchar_t path[32768];
    auto length = GetModuleFileNameW(nullptr, path, 32768);
    if (!length || length >= 32768)
        throw std::runtime_error("cannot locate surrogate executable");
    return std::filesystem::path(path).parent_path();
}
struct FrameHost
{
    bool ready = true, deny_install = false, deny_restore = false, fail_after_install = false,
         fail_read = false, read_failure_after_install = false, throw_original = false;
    uint64_t originals = 0;
    nf_frame_route route{original, this};
    static nf_status NF_CALL original(void *user, uint64_t)
    {
        auto &host = *static_cast<FrameHost *>(user);
        ++host.originals;
        if (host.throw_original)
            throw std::runtime_error("original frame failed");
        return NF_OK;
    }
    static nf_status NF_CALL is_ready(void *user, uint32_t *out)
    {
        *out = static_cast<FrameHost *>(user)->ready ? 1u : 0u;
        return NF_OK;
    }
    static nf_status NF_CALL read(void *user, nf_frame_route *out)
    {
        auto &host = *static_cast<FrameHost *>(user);
        if (host.fail_read)
            return NF_E_IO;
        *out = host.route;
        return NF_OK;
    }
    static bool same(nf_frame_route a, nf_frame_route b)
    {
        return a.callback == b.callback && a.user == b.user;
    }
    static nf_status NF_CALL exchange(void *user, const nf_frame_route *expected,
                                      const nf_frame_route *replacement)
    {
        auto &host = *static_cast<FrameHost *>(user);
        if (!same(host.route, *expected))
            return NF_E_CONFLICT;
        bool restoring = replacement->callback == original;
        if ((restoring && host.deny_restore) || (!restoring && host.deny_install))
            return NF_E_IO;
        host.route = *replacement;
        if (!restoring && host.read_failure_after_install)
            host.fail_read = true;
        return !restoring && host.fail_after_install ? NF_E_IO : NF_OK;
    }
    nf_bootstrap_host api()
    {
        return {sizeof(nf_bootstrap_host), 1, this, is_ready, read, exchange};
    }
    nf_status tick(uint64_t frame)
    {
        auto selected = route;
        return selected.callback(selected.user, frame);
    }
};
} // namespace nf_example
