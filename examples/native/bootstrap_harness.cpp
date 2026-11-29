#include "bootstrap_host.hpp"
#include <cstring>
#include <iostream>

namespace
{
nf_str text(std::string_view value) { return {value.data(), value.size()}; }
struct Counts
{
    uint64_t events = 0, tasks = 0;
};
void NF_CALL event(nf_context, const nf_event *, void *user)
{
    ++static_cast<Counts *>(user)->events;
}
void NF_CALL task(nf_context, void *user) { ++static_cast<Counts *>(user)->tasks; }
} // namespace
int main(int argc, char **argv)
{
    if (argc != 1 && !(argc == 2 && std::strcmp(argv[1], "--identity") == 0) &&
        !(argc == 3 && std::strcmp(argv[1], "--expected-sha256") == 0))
        return 2;
    HMODULE module = nullptr;
    const nf_bootstrap_api *api = nullptr;
    nf_bootstrap_token token = 0;
    nf_example::FrameHost host;
    Counts counts;
    int result = 1;
    try
    {
        auto path = nf_example::executable_directory() / L"NeonForge.Bootstrap.dll";
        module = LoadLibraryExW(path.c_str(), nullptr,
                                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module)
            throw std::runtime_error("bootstrap module unavailable");
        auto get = reinterpret_cast<nf_get_bootstrap_api_fn>(
            GetProcAddress(module, "nf_get_bootstrap_api"));
        if (!get || get(1, sizeof(nf_bootstrap_api), &api) != NF_OK)
            throw std::runtime_error("bootstrap ABI unavailable");
        char identity[65];
        uint64_t needed = 0;
        if (api->image_identity(identity, sizeof(identity), &needed) != NF_OK)
            throw std::runtime_error("image identity unavailable");
        if (argc == 2)
        {
            std::cout << "{\"image_sha256\":\"" << identity << "\",\"game_tested\":false}\n";
            result = 0;
        }
        else
        {
            nf_bootstrap_options options{sizeof(options), 0, text("data/bootstrap-demo"),
                                         text(argc == 3 ? argv[2] : identity)};
            auto target = host.api();
            if (api->create(&options, &target, &token) != NF_OK || api->start(token) != NF_OK)
                throw std::runtime_error("bootstrap start failed");
            nf_bootstrap_info info{};
            info.struct_size = sizeof(info);
            if (api->info(token, &info) != NF_OK)
                throw std::runtime_error("bootstrap information unavailable");
            using GetCore = nf_status(NF_CALL *)(uint32_t, uint32_t, const nf_api **);
            const nf_api *core = nullptr;
            auto get_core = reinterpret_cast<GetCore>(
                GetProcAddress(GetModuleHandleW(L"NeonForge.Core.dll"), "nf_get_api"));
            if (!get_core || get_core(1, sizeof(nf_api), &core) != NF_OK)
                throw std::runtime_error("core ABI unavailable");
            nf_token subscription = 0, queued = 0;
            if (core->event_subscribe(info.runtime, info.context, text("nf.bootstrap.frame"), event,
                                      &counts, &subscription) != NF_OK ||
                core->task_enqueue(info.runtime, info.context, task, &counts, &queued) != NF_OK)
                throw std::runtime_error("callback setup failed");
            for (uint64_t frame = 1; frame <= 3; ++frame)
                if (host.tick(frame) != NF_OK)
                    throw std::runtime_error("frame dispatch failed");
            if (api->stop(token) != NF_OK || api->release(token) != NF_OK)
                throw std::runtime_error("bootstrap cleanup blocked");
            token = 0;
            if (host.route.callback != nf_example::FrameHost::original || host.originals != 3 ||
                counts.events != 3 || counts.tasks != 1)
                throw std::runtime_error("surrogate counters differ");
            std::cout << "{\"mode\":\"offline-bootstrap-harness\",\"frames\":\"3\",\"original_"
                         "calls\":\"3\",\"events\":\"3\",\"tasks\":\"1\",\"hook_restored\":true,"
                         "\"runtime_released\":true,\"game_tested\":false}\n";
            result = 0;
        }
    }
    catch (const std::exception &error)
    {
        std::cerr << "NEONFORGE surrogate: " << error.what() << '\n';
    }
    bool clean = !token || (api && api->stop(token) == NF_OK && api->release(token) == NF_OK);
    if (clean && module)
        FreeLibrary(module);
    if (!clean)
        std::cerr << "Bootstrap ownership remains; module retained until process exit.\n";
    return clean ? result : 1;
}
