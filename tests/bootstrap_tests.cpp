#include "../examples/native/bootstrap_host.hpp"
#include "test.hpp"
#include <atomic>
#include <chrono>
#include <cstring>
#include <neonforge/jobs.h>
#include <thread>
using nf_example::FrameHost;
nf_str text(std::string_view value) { return {value.data(), value.size()}; }
struct Fixture
{
    HMODULE module = nullptr;
    const nf_bootstrap_api *api = nullptr;
    const nf_api *core = nullptr;
    FrameHost host;
    nf_bootstrap_token token = 0;
    std::string identity;
    Fixture()
    {
        auto path = nf_example::executable_directory() / L"NeonForge.Bootstrap.dll";
        module = LoadLibraryExW(path.c_str(), nullptr,
                                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        CHECK(module != nullptr);
        auto get = reinterpret_cast<nf_get_bootstrap_api_fn>(
            GetProcAddress(module, "nf_get_bootstrap_api"));
        CHECK(get && get(1, sizeof(nf_bootstrap_api), &api) == NF_OK);
        char hash[65];
        uint64_t needed = 0;
        CHECK(api->image_identity(hash, sizeof(hash), &needed) == NF_OK && needed == 65);
        identity = hash;
        auto host_api = host.api();
        nf_bootstrap_options options{sizeof(options), 0, text("data/bootstrap-tests"),
                                     text(identity)};
        CHECK(api->create(&options, &host_api, &token) == NF_OK && token);
        using Get = nf_status(NF_CALL *)(uint32_t, uint32_t, const nf_api **);
        auto core_module = GetModuleHandleW(L"NeonForge.Core.dll");
        CHECK(core_module);
        auto get_core = reinterpret_cast<Get>(GetProcAddress(core_module, "nf_get_api"));
        CHECK(get_core && get_core(1, sizeof(nf_api), &core) == NF_OK);
    }
    ~Fixture()
    {
        bool clean = !token || (api->stop(token) == NF_OK && api->release(token) == NF_OK);
        if (clean && module)
            FreeLibrary(module);
    }
    nf_bootstrap_info info()
    {
        nf_bootstrap_info value{};
        value.struct_size = sizeof(value);
        CHECK(api->info(token, &value) == NF_OK);
        return value;
    }
    void start() { CHECK(api->start(token) == NF_OK); }
};
TEST(bootstrap_abi_options_and_identity_gate)
{
    Fixture f;
    auto get =
        reinterpret_cast<nf_get_bootstrap_api_fn>(GetProcAddress(f.module, "nf_get_bootstrap_api"));
    const nf_bootstrap_api *out = reinterpret_cast<const nf_bootstrap_api *>(1);
    CHECK(get(2, sizeof(*out), &out) == NF_E_ABI && out == nullptr);
    CHECK(get(1, sizeof(*out) - 1, &out) == NF_E_ABI &&
          get(1, sizeof(*out), nullptr) == NF_E_ARGUMENT);
    auto host = f.host.api();
    nf_bootstrap_options options{sizeof(options), 0, text("data/bootstrap-tests"), text("bad")};
    nf_bootstrap_token token = 99;
    CHECK(f.api->create(&options, &host, &token) == NF_E_ARGUMENT && token == 0);
    std::string wrong(64, '0');
    options.expected_image_sha256 = text(wrong);
    CHECK(f.api->create(&options, &host, &token) == NF_OK);
    CHECK(f.api->start(token) == NF_E_CONFLICT);
    nf_bootstrap_info info{};
    info.struct_size = sizeof(info);
    CHECK(f.api->info(token, &info) == NF_OK && info.state == NF_BOOTSTRAP_DETACHED &&
          !info.runtime);
    CHECK(f.api->release(token) == NF_OK);
    f.host.ready = false;
    CHECK(f.api->start(f.token) == NF_E_STATE && f.info().state == NF_BOOTSTRAP_DETACHED);
    CHECK(f.host.route.callback == FrameHost::original && f.host.originals == 0);
}
struct Observed
{
    unsigned events = 0, tasks = 0;
    uint64_t frame = 0;
};
void NF_CALL event(nf_context, const nf_event *value, void *user)
{
    auto &seen = *static_cast<Observed *>(user);
    CHECK(value->payload.size == sizeof(nf_bootstrap_frame));
    nf_bootstrap_frame frame{};
    std::memcpy(&frame, value->payload.data, sizeof(frame));
    seen.frame = frame.frame;
    ++seen.events;
}
void NF_CALL task(nf_context, void *user) { ++static_cast<Observed *>(user)->tasks; }
TEST(bootstrap_routes_original_events_and_deferred_tasks)
{
    Observed seen;
    Fixture f;
    f.start();
    auto initial = f.info();
    CHECK(initial.state == NF_BOOTSTRAP_ATTACHED && initial.route_installed && initial.runtime);
    nf_token subscription = 0, queued = 0;
    CHECK(f.core->event_subscribe(initial.runtime, initial.context, text("nf.bootstrap.frame"),
                                  event, &seen, &subscription) == NF_OK);
    CHECK(f.core->task_enqueue(initial.runtime, initial.context, task, &seen, &queued) == NF_OK);
    for (uint64_t frame = 1; frame <= 3; ++frame)
        CHECK(f.host.tick(frame) == NF_OK);
    CHECK(f.host.originals == 3 && seen.events == 3 && seen.tasks == 1 && seen.frame == 3 &&
          f.info().frames == 3);
    CHECK(f.api->stop(f.token) == NF_OK && f.info().state == NF_BOOTSTRAP_DETACHED &&
          !f.info().runtime);
    CHECK(f.host.route.callback == FrameHost::original && f.host.tick(4) == NF_OK &&
          seen.events == 3);
}
struct Reentry
{
    Fixture *fixture = nullptr;
    nf_status tick = NF_OK, stop = NF_OK, release = NF_OK;
};
void NF_CALL reenter(nf_context, const nf_event *, void *user)
{
    auto &r = *static_cast<Reentry *>(user);
    r.tick = r.fixture->host.tick(99);
    r.stop = r.fixture->api->stop(r.fixture->token);
    r.release = r.fixture->api->release(r.fixture->token);
}
TEST(bootstrap_callback_reentry_and_wrong_threads_are_refused)
{
    Reentry result;
    Fixture f;
    result.fixture = &f;
    f.start();
    auto info = f.info();
    nf_token token = 0;
    CHECK(f.core->event_subscribe(info.runtime, info.context, text("nf.bootstrap.frame"), reenter,
                                  &result, &token) == NF_OK);
    CHECK(f.host.tick(1) == NF_OK && result.tick == NF_E_STATE && result.stop == NF_E_BUSY &&
          result.release == NF_E_BUSY);
    nf_status status = NF_OK;
    std::thread other([&] { status = f.host.tick(2); });
    other.join();
    CHECK(status == NF_E_THREAD);
    CHECK(f.host.originals == 1 && f.info().frames == 1);
}
TEST(bootstrap_failed_installation_rolls_back_or_retains_ownership)
{
    Fixture f;
    f.host.deny_install = true;
    CHECK(f.api->start(f.token) == NF_E_IO);
    CHECK(f.info().state == NF_BOOTSTRAP_DETACHED && !f.info().runtime);
    f.host.deny_install = false;
    f.host.fail_after_install = true;
    CHECK(f.api->start(f.token) == NF_E_IO && f.info().state == NF_BOOTSTRAP_DETACHED &&
          !f.info().runtime);
    f.host.deny_restore = true;
    CHECK(f.api->start(f.token) == NF_E_BUSY && f.info().state == NF_BOOTSTRAP_BLOCKED &&
          f.info().runtime);
    CHECK(f.api->release(f.token) == NF_E_BUSY);
    f.host.deny_restore = false;
    f.host.fail_after_install = false;
    CHECK(f.api->stop(f.token) == NF_OK);
}
nf_status NF_CALL foreign(void *, uint64_t) { return NF_OK; }
TEST(bootstrap_foreign_route_is_never_overwritten)
{
    Fixture f;
    f.start();
    auto ours = f.host.route;
    f.host.route = {foreign, &f.host};
    CHECK(f.api->stop(f.token) == NF_E_CONFLICT && f.info().state == NF_BOOTSTRAP_BLOCKED);
    CHECK(f.host.route.callback == foreign && f.api->release(f.token) == NF_E_BUSY);
    f.host.route = ours;
    CHECK(f.api->stop(f.token) == NF_OK && f.host.route.callback == FrameHost::original);
}
TEST(bootstrap_runtime_cleanup_can_be_retried_after_route_removal)
{
    Fixture f;
    f.start();
    auto info = f.info();
    nf_context extra = 0;
    CHECK(f.core->context_create(info.runtime, text("bootstrap.extra"), &extra) == NF_OK);
    CHECK(f.api->stop(f.token) == NF_E_BUSY && f.info().state == NF_BOOTSTRAP_BLOCKED &&
          !f.info().route_installed);
    CHECK(f.host.route.callback == FrameHost::original && f.api->release(f.token) == NF_E_BUSY);
    CHECK(f.core->context_close(info.runtime, extra) == NF_OK &&
          f.core->context_release(info.runtime, extra) == NF_OK);
    CHECK(f.api->stop(f.token) == NF_OK && !f.info().runtime);
}
TEST(bootstrap_readback_faults_preserve_a_repairable_instance)
{
    Fixture f;
    f.host.fail_read = true;
    CHECK(f.api->start(f.token) == NF_E_IO && !f.info().runtime);
    f.host.fail_read = false;
    f.host.read_failure_after_install = true;
    CHECK(f.api->start(f.token) == NF_E_BUSY && f.info().state == NF_BOOTSTRAP_BLOCKED);
    f.host.fail_read = false;
    f.host.read_failure_after_install = false;
    CHECK(f.api->stop(f.token) == NF_OK);
}
TEST(bootstrap_original_exceptions_are_contained)
{
    Fixture f;
    f.start();
    f.host.throw_original = true;
    CHECK(f.host.tick(1) == NF_E_CALLBACK && f.info().errors == 1);
    f.host.throw_original = false;
    CHECK(f.host.tick(2) == NF_OK);
    CHECK(f.api->stop(f.token) == NF_OK);
}
TEST(bootstrap_readiness_loss_suppresses_runtime_dispatch)
{
    Observed seen;
    Fixture f;
    f.start();
    auto info = f.info();
    nf_token token = 0;
    CHECK(f.core->event_subscribe(info.runtime, info.context, text("nf.bootstrap.frame"), event,
                                  &seen, &token) == NF_OK);
    f.host.ready = false;
    CHECK(f.host.tick(1) == NF_E_STATE && seen.events == 0 && f.host.originals == 1);
    f.host.ready = true;
    CHECK(f.host.tick(2) == NF_OK && seen.events == 1);
}
TEST(bootstrap_instance_limit_releases_capacity)
{
    Fixture f;
    auto host = f.host.api();
    nf_bootstrap_options options{sizeof(options), 0, text("data/bootstrap-tests"),
                                 text(f.identity)};
    std::vector<nf_bootstrap_token> tokens;
    for (unsigned i = 1; i < 64; ++i)
    {
        nf_bootstrap_token token = 0;
        CHECK(f.api->create(&options, &host, &token) == NF_OK);
        tokens.push_back(token);
    }
    nf_bootstrap_token token = 77;
    auto status = f.api->create(&options, &host, &token);
    for (auto existing : tokens)
        CHECK(f.api->release(existing) == NF_OK);
    CHECK(status == NF_E_LIMIT && token == 0);
    CHECK(f.api->create(&options, &host, &token) == NF_OK && f.api->release(token) == NF_OK);
}
struct JobState
{
    const nf_jobs_api *jobs = nullptr;
    std::atomic<bool> started{false};
    bool wait = false;
    unsigned completed = 0;
    uint64_t result = 0;
};
nf_status NF_CALL job_work(nf_bytes, const nf_job_cancel *cancel, nf_job_output *output, void *user)
{
    auto &state = *static_cast<JobState *>(user);
    state.started = true;
    while (state.wait && !state.jobs->cancel_requested(cancel))
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    if (output->capacity >= 8)
    {
        uint64_t result = 42;
        std::memcpy(output->data, &result, 8);
        output->size = 8;
    }
    return NF_OK;
}
void NF_CALL job_complete(nf_context, nf_token, nf_status status, nf_bytes bytes, void *user)
{
    auto &state = *static_cast<JobState *>(user);
    CHECK(status == NF_OK && bytes.size == 8);
    std::memcpy(&state.result, bytes.data, 8);
    ++state.completed;
}
TEST(bootstrap_pumps_workers_and_cancels_pending_work_before_shutdown)
{
    JobState state;
    Fixture f;
    f.start();
    auto info = f.info();
    using Get = nf_status(NF_CALL *)(uint32_t, uint32_t, const nf_jobs_api **);
    auto get = reinterpret_cast<Get>(
        GetProcAddress(GetModuleHandleW(L"NeonForge.Core.dll"), "nf_get_jobs_api"));
    CHECK(get && get(1, sizeof(nf_jobs_api), &state.jobs) == NF_OK);
    nf_token token = 0;
    CHECK(state.jobs->submit(info.runtime, info.context, job_work, job_complete, &state,
                             {nullptr, 0}, 8, &token) == NF_OK);
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    nf_job_stats stats{};
    stats.struct_size = sizeof(stats);
    do
    {
        CHECK(state.jobs->stats(info.runtime, info.context, &stats) == NF_OK);
        if (!stats.ready)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (!stats.ready && std::chrono::steady_clock::now() < deadline);
    CHECK(stats.ready == 1 && f.host.tick(1) == NF_OK && state.completed == 1 &&
          state.result == 42);
    state.wait = true;
    state.started = false;
    CHECK(state.jobs->submit(info.runtime, info.context, job_work, job_complete, &state,
                             {nullptr, 0}, 8, &token) == NF_OK);
    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!state.started && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(state.started && f.api->stop(f.token) == NF_OK && state.completed == 1);
}
TEST(bootstrap_repeated_load_start_stop_and_unload)
{
    for (unsigned i = 0; i < 32; ++i)
    {
        Fixture f;
        f.start();
        CHECK(f.host.tick(i) == NF_OK);
        CHECK(f.api->stop(f.token) == NF_OK);
    }
}
int main() { return run_tests(); }
