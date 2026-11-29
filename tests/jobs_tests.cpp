#include "test.hpp"
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <neonforge/jobs.h>
#include <thread>
#include <windows.h>
using namespace std::chrono_literals;
const nf_api *core;
const nf_jobs_api *jobs;
nf_str text(std::string_view s) { return {s.data(), s.size()}; }
template <class F> void until(F done)
{
    auto end = std::chrono::steady_clock::now() + 3s;
    while (!done() && std::chrono::steady_clock::now() < end)
        std::this_thread::sleep_for(1ms);
    CHECK(done());
}
struct Fixture
{
    nf_runtime *runtime = nullptr;
    nf_context a = 0, b = 0;
    std::vector<nf_context> extra;
    Fixture()
    {
        auto u = (std::filesystem::current_path() / "jobs-test-data").u8string();
        std::string root(reinterpret_cast<const char *>(u.data()), u.size());
        nf_runtime_options options{sizeof(options), 0, text(root)};
        CHECK(core->runtime_create(&options, &runtime) == NF_OK);
        CHECK(core->context_create(runtime, text("jobs.first"), &a) == NF_OK);
        CHECK(core->context_create(runtime, text("jobs.second"), &b) == NF_OK);
    }
    ~Fixture()
    {
        for (auto c : extra)
        {
            core->context_close(runtime, c);
            core->context_release(runtime, c);
        }
        for (auto c : {a, b})
            if (c)
            {
                core->context_close(runtime, c);
                core->context_release(runtime, c);
            }
        core->runtime_destroy(runtime);
    }
    nf_job_stats stats(nf_context c = 0)
    {
        nf_job_stats s{};
        s.struct_size = sizeof(s);
        CHECK(jobs->stats(runtime, c ? c : a, &s) == NF_OK);
        return s;
    }
};
struct State
{
    std::thread::id main = std::this_thread::get_id();
    std::atomic<bool> offthread{false};
    std::atomic<unsigned> started{0};
    std::atomic<bool> release{false};
    unsigned completed = 0;
    nf_status status = NF_E_STATE;
    uint64_t result = 0;
};
nf_status NF_CALL work(nf_bytes input, const nf_job_cancel *cancel, nf_job_output *out, void *user)
{
    auto &s = *static_cast<State *>(user);
    s.offthread.store(std::this_thread::get_id() != s.main);
    s.started.fetch_add(1);
    while (!s.release.load() && !jobs->cancel_requested(cancel))
        std::this_thread::sleep_for(1ms);
    if (input.size == 8 && out->capacity >= 8)
    {
        std::memcpy(out->data, input.data, 8);
        out->size = 8;
    }
    return NF_OK;
}
void NF_CALL complete(nf_context, nf_token, nf_status status, nf_bytes result, void *user)
{
    auto &s = *static_cast<State *>(user);
    CHECK(std::this_thread::get_id() == s.main);
    s.status = status;
    if (result.size == 8)
        std::memcpy(&s.result, result.data, 8);
    ++s.completed;
}
nf_token submit(Fixture &f, State &s, nf_context c = 0, nf_job_work_fn fn = work)
{
    uint64_t input = 42;
    nf_token token = 0;
    CHECK(jobs->submit(f.runtime, c ? c : f.a, fn, complete, &s, {&input, 8}, 8, &token) == NF_OK);
    return token;
}
TEST(jobs_negotiation_and_arguments)
{
    const nf_jobs_api *out = reinterpret_cast<const nf_jobs_api *>(1);
    CHECK(nf_get_jobs_api(2, sizeof(*out), &out) == NF_E_ABI && out == nullptr);
    CHECK(nf_get_jobs_api(1, sizeof(*out) - 1, &out) == NF_E_ABI);
    CHECK(nf_get_jobs_api(1, sizeof(*out), nullptr) == NF_E_ARGUMENT);
    Fixture f;
    State s;
    nf_token token = 99;
    CHECK(jobs->submit(f.runtime, f.a, nullptr, complete, &s, {nullptr, 0}, 8, &token) ==
              NF_E_ARGUMENT &&
          token == 0);
    CHECK(jobs->submit(f.runtime, f.a, work, complete, &s, {nullptr, 1}, 8, &token) ==
          NF_E_ARGUMENT);
    CHECK(jobs->submit(f.runtime, f.a, work, complete, &s, {nullptr, 0}, 65537, &token) ==
          NF_E_LIMIT);
    CHECK(jobs->cancel_requested(nullptr) == 1);
}
TEST(jobs_copy_input_and_complete_on_creating_thread)
{
    State s;
    Fixture f;
    auto t = submit(f, s);
    until([&] { return s.started.load() == 1; });
    CHECK(s.offthread.load());
    CHECK(f.stats().running == 1 && s.completed == 0);
    s.release = true;
    until([&] { return f.stats().ready == 1; });
    uint32_t ran = 99;
    CHECK(jobs->pump(f.runtime, 1, &ran) == NF_OK && ran == 1);
    CHECK(s.completed == 1 && s.result == 42 && s.status == NF_OK);
    CHECK(f.stats().retained_bytes == 0 && jobs->cancel(f.runtime, f.a, t) == NF_E_HANDLE);
}
TEST(jobs_cancel_running_and_ready_suppresses_callbacks)
{
    State s;
    Fixture f;
    auto t = submit(f, s);
    until([&] { return s.started.load() == 1; });
    CHECK(jobs->cancel(f.runtime, f.b, t) == NF_E_OWNER);
    CHECK(jobs->cancel(f.runtime, f.a, t) == NF_OK);
    CHECK(f.stats().retained_bytes == 0 && s.completed == 0);
    s.release = true;
    t = submit(f, s);
    until([&] { return f.stats().ready == 1; });
    CHECK(jobs->cancel(f.runtime, f.a, t) == NF_OK);
    uint32_t ran = 99;
    CHECK(jobs->pump(f.runtime, 8, &ran) == NF_OK && ran == 0 && s.completed == 0);
}
TEST(jobs_context_close_waits_and_prevents_new_work)
{
    State s;
    Fixture f;
    submit(f, s);
    until([&] { return s.started.load() == 1; });
    CHECK(core->context_close(f.runtime, f.a) == NF_OK);
    CHECK(f.stats().retained_bytes == 0 && s.completed == 0);
    nf_token token = 99;
    CHECK(jobs->submit(f.runtime, f.a, work, complete, &s, {nullptr, 0}, 0, &token) == NF_E_STATE &&
          token == 0);
    CHECK(core->context_release(f.runtime, f.a) == NF_OK);
    f.a = 0;
    uint32_t ran = 0;
    CHECK(jobs->pump(f.runtime, 8, &ran) == NF_OK && ran == 0);
}
nf_status NF_CALL throws(nf_bytes, const nf_job_cancel *, nf_job_output *, void *)
{
    throw std::runtime_error("work failed");
}
nf_status NF_CALL bad_output(nf_bytes, const nf_job_cancel *, nf_job_output *out, void *)
{
    out->size = out->capacity + 1;
    return NF_OK;
}
TEST(jobs_work_failures_are_results)
{
    for (auto fn : {throws, bad_output})
    {
        State s;
        Fixture f;
        submit(f, s, 0, fn);
        until([&] { return f.stats().ready == 1; });
        uint32_t ran = 0;
        CHECK(jobs->pump(f.runtime, 8, &ran) == NF_OK && ran == 1);
        CHECK(s.completed == 1 && s.status == (fn == throws ? NF_E_CALLBACK : NF_E_ARGUMENT) &&
              s.result == 0);
    }
}
TEST(jobs_queued_cancellation_and_quota_recovery)
{
    State s;
    Fixture f;
    submit(f, s);
    submit(f, s);
    until([&] { return s.started.load() == 2; });
    nf_token queued = submit(f, s);
    CHECK(f.stats().queued == 1);
    CHECK(jobs->cancel(f.runtime, f.a, queued) == NF_OK && f.stats().queued == 0);
    for (unsigned i = 2; i < 64; ++i)
        submit(f, s);
    nf_token token = 99;
    CHECK(jobs->submit(f.runtime, f.a, work, complete, &s, {nullptr, 0}, 0, &token) == NF_E_LIMIT &&
          token == 0);
    CHECK(core->context_close(f.runtime, f.a) == NF_OK && f.stats().retained_bytes == 0);
    CHECK(s.started.load() == 2 && s.completed == 0);
}
TEST(jobs_api_calls_from_workers_are_rejected)
{
    Fixture f;
    nf_status result = NF_OK;
    std::thread thread(
        [&]
        {
            nf_job_stats stats{};
            stats.struct_size = sizeof(stats);
            result = jobs->stats(f.runtime, f.a, &stats);
        });
    thread.join();
    CHECK(result == NF_E_THREAD);
}
struct Resubmit
{
    Fixture *fixture;
    unsigned calls = 0;
};
nf_status NF_CALL immediate(nf_bytes, const nf_job_cancel *, nf_job_output *, void *);
void NF_CALL again(nf_context owner, nf_token, nf_status, nf_bytes, void *user)
{
    auto &state = *static_cast<Resubmit *>(user);
    ++state.calls;
    if (state.calls == 1)
    {
        nf_token token = 0;
        CHECK(jobs->submit(state.fixture->runtime, owner, immediate, again, &state, {nullptr, 0}, 0,
                           &token) == NF_OK);
    }
}
struct CallbackState
{
    Fixture *fixture;
    State *work_state;
    nf_token later = 0;
    nf_status nested = NF_OK, released = NF_OK;
    unsigned calls = 0;
    bool close = false, fail = false;
};
void NF_CALL mutate(nf_context c, nf_token, nf_status, nf_bytes, void *user)
{
    auto &s = *static_cast<CallbackState *>(user);
    ++s.calls;
    uint32_t ran = 77;
    s.nested = jobs->pump(s.fixture->runtime, 8, &ran);
    CHECK(ran == 0);
    if (s.later)
        CHECK(jobs->cancel(s.fixture->runtime, c, s.later) == NF_OK);
    if (s.close)
    {
        CHECK(core->context_close(s.fixture->runtime, c) == NF_OK);
        s.released = core->context_release(s.fixture->runtime, c);
    }
    if (s.fail)
        throw std::runtime_error("completion failed");
}
nf_status NF_CALL immediate(nf_bytes, const nf_job_cancel *, nf_job_output *, void *)
{
    return NF_OK;
}
TEST(jobs_submitted_during_completion_wait_for_next_pump)
{
    Fixture f;
    Resubmit state{&f};
    nf_token token = 0;
    CHECK(jobs->submit(f.runtime, f.a, immediate, again, &state, {nullptr, 0}, 0, &token) == NF_OK);
    until([&] { return f.stats().ready == 1; });
    uint32_t ran = 0;
    CHECK(jobs->pump(f.runtime, 8, &ran) == NF_OK && ran == 1 && state.calls == 1);
    until([&] { return f.stats().ready == 1; });
    CHECK(jobs->pump(f.runtime, 8, &ran) == NF_OK && ran == 1 && state.calls == 2);
}
TEST(jobs_global_count_limit_and_runtime_thread_guard)
{
    State worker;
    Fixture f;
    for (const char *id : {"jobs.third", "jobs.fourth", "jobs.fifth"})
    {
        nf_context c = 0;
        CHECK(core->context_create(f.runtime, text(id), &c) == NF_OK);
        f.extra.push_back(c);
    }
    for (auto owner : {f.a, f.b, f.extra[0], f.extra[1]})
        for (unsigned i = 0; i < 64; ++i)
        {
            nf_token token = 0;
            CHECK(jobs->submit(f.runtime, owner, work, complete, &worker, {nullptr, 0}, 0,
                               &token) == NF_OK);
        }
    nf_token token = 7;
    CHECK(jobs->submit(f.runtime, f.extra[2], work, complete, &worker, {nullptr, 0}, 0, &token) ==
              NF_E_LIMIT &&
          token == 0);
    nf_capability capability{};
    capability.struct_size = sizeof(capability);
    CHECK(core->capability_query(f.runtime, text("nf.jobs"), &capability) == NF_OK &&
          capability.offline_tested && !capability.game_tested);
    nf_status status = NF_OK;
    std::thread other(
        [&]
        {
            uint32_t ran = 99;
            status = jobs->pump(f.runtime, 8, &ran);
        });
    other.join();
    CHECK(status == NF_E_THREAD);
}
TEST(jobs_completion_mutation_reentrancy_and_close)
{
    State worker;
    Fixture f;
    CallbackState callback{&f, &worker};
    nf_token first = 0;
    CHECK(jobs->submit(f.runtime, f.a, immediate, mutate, &callback, {nullptr, 0}, 0, &first) ==
          NF_OK);
    callback.later = submit(f, worker);
    worker.release = true;
    until([&] { return f.stats().ready == 2; });
    uint32_t ran = 0;
    CHECK(jobs->pump(f.runtime, 8, &ran) == NF_OK && ran == 1);
    CHECK(callback.calls == 1 && callback.nested == NF_E_STATE && worker.completed == 0);
    callback.later = 0;
    callback.close = true;
    CHECK(jobs->submit(f.runtime, f.a, immediate, mutate, &callback, {nullptr, 0}, 0, &first) ==
          NF_OK);
    until([&] { return f.stats().ready == 1; });
    CHECK(jobs->pump(f.runtime, 8, &ran) == NF_OK && callback.released == NF_E_BUSY);
    CHECK(core->context_release(f.runtime, f.a) == NF_OK);
    f.a = 0;
}
TEST(jobs_completion_exceptions_are_counted)
{
    State worker;
    Fixture f;
    CallbackState callback{&f, &worker};
    callback.fail = true;
    nf_token token = 0;
    CHECK(jobs->submit(f.runtime, f.a, immediate, mutate, &callback, {nullptr, 0}, 0, &token) ==
          NF_OK);
    until([&] { return f.stats().ready == 1; });
    uint32_t ran = 0;
    CHECK(jobs->pump(f.runtime, 8, &ran) == NF_E_CALLBACK && ran == 1);
    nf_stats stats{};
    stats.struct_size = sizeof(stats);
    CHECK(core->stats(f.runtime, &stats) == NF_OK);
    CHECK(stats.callback_errors == 1 && f.stats().retained_bytes == 0);
}
TEST(jobs_runtime_buffer_quota_is_reclaimed)
{
    State worker;
    Fixture f;
    std::vector<unsigned char> input(65536, 1);
    nf_token token = 0;
    for (unsigned i = 0; i < 64; ++i)
        CHECK(jobs->submit(f.runtime, f.a, work, complete, &worker, {input.data(), input.size()},
                           65536, &token) == NF_OK);
    CHECK(jobs->submit(f.runtime, f.b, work, complete, &worker, {input.data(), input.size()}, 65536,
                       &token) == NF_E_LIMIT);
    CHECK(f.stats().retained_bytes == 8388608);
    CHECK(core->context_close(f.runtime, f.a) == NF_OK);
    CHECK(jobs->submit(f.runtime, f.b, immediate, complete, &worker, {nullptr, 0}, 0, &token) ==
          NF_OK);
}
struct DllState
{
    const nf_jobs_api *api;
    HANDLE started;
    LONG completions;
};
TEST(jobs_real_dll_close_finishes_before_unload)
{
    Fixture f;
    auto dll = LoadLibraryW(L"nf_jobs_plugin.dll");
    CHECK(dll != nullptr);
    auto fn = reinterpret_cast<nf_job_work_fn>(GetProcAddress(dll, "worker"));
    auto callback = reinterpret_cast<nf_job_complete_fn>(GetProcAddress(dll, "completion"));
    DllState state{jobs, CreateEventW(nullptr, TRUE, FALSE, nullptr), 0};
    CHECK(state.started != nullptr);
    nf_token token = 0;
    auto status = jobs->submit(f.runtime, f.a, fn, callback, &state, {nullptr, 0}, 0, &token);
    auto started = WaitForSingleObject(state.started, 3000);
    auto closed = core->context_close(f.runtime, f.a);
    auto unloaded = FreeLibrary(dll);
    CloseHandle(state.started);
    CHECK(status == NF_OK && started == WAIT_OBJECT_0 && closed == NF_OK && unloaded);
    CHECK(state.completions == 0);
    uint32_t ran = 0;
    CHECK(jobs->pump(f.runtime, 8, &ran) == NF_OK && ran == 0);
}
TEST(jobs_repeated_close_cycles_leave_no_stale_runtime)
{
    nf_runtime *expired = nullptr;
    for (unsigned cycle = 0; cycle < 64; ++cycle)
    {
        State worker;
        Fixture f;
        if (expired)
        {
            nf_job_stats stats{};
            stats.struct_size = sizeof(stats);
            CHECK(jobs->stats(expired, f.a, &stats) == NF_E_HANDLE);
        }
        submit(f, worker);
        submit(f, worker);
        CHECK(core->context_close(f.runtime, f.a) == NF_OK);
        auto stats = f.stats();
        CHECK(stats.queued == 0 && stats.running == 0 && stats.ready == 0 &&
              stats.retained_bytes == 0);
        CHECK(worker.completed == 0);
        expired = f.runtime;
    }
}
int main()
{
    CHECK(nf_get_api(1, sizeof(nf_api), &core) == NF_OK);
    CHECK(nf_get_jobs_api(1, sizeof(nf_jobs_api), &jobs) == NF_OK);
    return run_tests();
}
