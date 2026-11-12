#include "test.hpp"
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <neonforge/jobs.h>
#include <neonforge/typed.h>
#include <thread>
#include <windows.h>

const nf_api *core = nullptr;
const nf_typed_api *typed = nullptr;
const nf_jobs_api *jobs = nullptr;
size_t rounds = 256;
nf_str text(std::string_view value) { return {value.data(), value.size()}; }
void NF_CALL event(nf_context, const nf_event *, void *user) { ++*static_cast<unsigned *>(user); }
void NF_CALL task(nf_context, void *user) { ++*static_cast<unsigned *>(user); }
nf_status NF_CALL echo(nf_context, nf_context, const nf_value *input, uint32_t, nf_value *output,
                       void *)
{
    *output = input[0];
    return NF_OK;
}
struct Work
{
    std::atomic<unsigned> called{0};
    unsigned completed = 0;
    bool invalid = false;
    std::thread::id owner = std::this_thread::get_id();
};
nf_status NF_CALL work(nf_bytes input, const nf_job_cancel *, nf_job_output *output, void *user)
{
    auto &state = *static_cast<Work *>(user);
    ++state.called;
    if (input.size != sizeof(uint64_t) || output->capacity < sizeof(uint64_t))
        return NF_E_ARGUMENT;
    std::memcpy(output->data, input.data, sizeof(uint64_t));
    output->size = sizeof(uint64_t);
    return NF_OK;
}
void NF_CALL completed(nf_context, nf_token, nf_status status, nf_bytes output, void *user)
{
    auto &state = *static_cast<Work *>(user);
    uint64_t result = 0;
    if (output.size == sizeof(result))
        std::memcpy(&result, output.data, sizeof(result));
    state.invalid |= std::this_thread::get_id() != state.owner || status != NF_OK ||
                     output.size != sizeof(result) || result != 42;
    ++state.completed;
}

TEST(repeated_owner_churn_releases_all_runtime_resources)
{
    auto path = std::filesystem::current_path() /
                ("longevity-data-" + std::to_string(GetCurrentProcessId()));
    auto utf8 = path.u8string();
    std::string root(reinterpret_cast<const char *>(utf8.data()), utf8.size());
    nf_runtime_options options{sizeof(options), 0, text(root)};
    nf_runtime *runtime = nullptr;
    CHECK(core->runtime_create(&options, &runtime) == NF_OK);
    struct Destroy
    {
        nf_runtime *runtime;
        ~Destroy() { core->runtime_destroy(runtime); }
    } destroy{runtime};
    nf_context stale = 0;
    nf_token old_function = 0, old_result = 0;
    unsigned events = 0, tasks = 0;
    for (size_t round = 0; round < rounds; ++round)
    {
        uint32_t kind = round % 3 == 0   ? NF_VALUE_UTF8
                        : round % 3 == 1 ? NF_VALUE_DATA
                                         : NF_VALUE_VECTOR3;
        nf_signature signature{sizeof(signature), kind, 1, 0, &kind};
        const std::string payload = kind == NF_VALUE_DATA ? R"({"type":"vector3","value":[1,2,3]})"
                                                          : std::string("owned\0payload", 13);
        nf_context provider = 0, caller = 0;
        CHECK(core->context_create(runtime, text("longevity.provider"), &provider) == NF_OK);
        CHECK(core->context_create(runtime, text("longevity.caller"), &caller) == NF_OK);
        CHECK(provider != stale && caller != stale);
        if (stale)
        {
            nf_context_stats invalid{};
            invalid.struct_size = sizeof(invalid);
            CHECK(core->context_stats(runtime, stale, &invalid) == NF_E_HANDLE);
            nf_token result = 99;
            CHECK(typed->function_invoke(runtime, caller, old_function, nullptr, 0, &result) ==
                      NF_E_HANDLE &&
                  result == 0);
            CHECK(typed->result_release(runtime, caller, old_result) == NF_E_HANDLE);
        }
        nf_token subscription = 0, pending = 0, function = 0, result = 0, published = 0;
        CHECK(core->event_subscribe(runtime, provider, text("longevity.event"), event, &events,
                                    &subscription) == NF_OK);
        CHECK(core->event_emit(runtime, caller, text("longevity.event"), {}) == NF_OK);
        CHECK(core->task_enqueue(runtime, provider, task, &tasks, &pending) == NF_OK);
        if (round % 2)
        {
            uint32_t ran = 0;
            CHECK(core->task_pump(runtime, 1, &ran) == NF_OK && ran == 1);
        }
        CHECK(typed->function_register(runtime, provider, text("longevity.echo"), &signature, echo,
                                       nullptr, &function) == NF_OK);
        nf_value value{};
        value.struct_size = sizeof(value);
        value.kind = kind;
        if (kind == NF_VALUE_VECTOR3)
            value.as.vector3 = {1, 2, 3};
        else
            value.as.text = text(payload);
        CHECK(typed->function_invoke(runtime, caller, function, &value, 1, &result) == NF_OK);
        const uint64_t service_table = 42;
        CHECK(core->service_publish(runtime, provider, text("longevity.service"), 1, &service_table,
                                    sizeof(service_table), &published) == NF_OK);
        nf_service service{};
        CHECK(core->service_acquire(runtime, caller, text("longevity.service"), 1,
                                    sizeof(service_table), &service) == NF_OK);
        CHECK(*static_cast<const uint64_t *>(service.table) == 42);

        Work state;
        uint64_t input = 42;
        nf_token active[4]{};
        for (auto &token : active)
            CHECK(jobs->submit(runtime, provider, work, completed, &state, {&input, sizeof(input)},
                               sizeof(input), &token) == NF_OK);
        CHECK(jobs->cancel(runtime, provider, active[0]) == NF_OK);
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (state.completed != 3 && std::chrono::steady_clock::now() < deadline)
        {
            uint32_t ran = 0;
            CHECK(jobs->pump(runtime, 8, &ran) == NF_OK);
            if (state.completed != 3)
                std::this_thread::yield();
        }
        CHECK(state.completed == 3 && !state.invalid);
        nf_job_stats job_stats{};
        job_stats.struct_size = sizeof(job_stats);
        CHECK(jobs->stats(runtime, provider, &job_stats) == NF_OK);
        CHECK(job_stats.queued == 0 && job_stats.running == 0 && job_stats.ready == 0 &&
              job_stats.retained_bytes == 0);
        for (auto &token : active)
            CHECK(jobs->submit(runtime, provider, work, completed, &state, {&input, sizeof(input)},
                               sizeof(input), &token) == NF_OK);
        CHECK(core->context_close(runtime, provider) == NF_OK);
        CHECK(core->context_release(runtime, provider) == NF_E_BUSY);
        nf_value read{};
        read.struct_size = sizeof(read);
        uint64_t needed = 0;
        char buffer[64]{};
        CHECK(typed->result_read(runtime, caller, result, &read, buffer, sizeof(buffer), &needed) ==
              NF_OK);
        CHECK(read.kind == kind);
        if (kind == NF_VALUE_VECTOR3)
            CHECK(needed == 0 && read.as.vector3.x == 1 && read.as.vector3.y == 2 &&
                  read.as.vector3.z == 3);
        else
            CHECK(read.as.text.size == payload.size() &&
                  std::memcmp(read.as.text.data, payload.data(), payload.size()) == 0);
        CHECK(core->context_close(runtime, caller) == NF_OK);
        CHECK(core->context_release(runtime, caller) == NF_OK);
        CHECK(core->context_release(runtime, provider) == NF_OK);
        stale = provider;
        old_function = function;
        old_result = result;
        uint32_t ran = 99;
        CHECK(jobs->pump(runtime, 8, &ran) == NF_OK && ran == 0 && state.completed == 3);
        CHECK(core->task_pump(runtime, 8, &ran) == NF_OK && ran == 0);
        nf_stats stats{};
        stats.struct_size = sizeof(stats);
        CHECK(core->stats(runtime, &stats) == NF_OK);
        CHECK(stats.contexts == 0 && stats.subscriptions == 0 && stats.queued_tasks == 0 &&
              stats.services == 0 && stats.leases == 0);
        nf_typed_stats typed_stats{};
        typed_stats.struct_size = sizeof(typed_stats);
        CHECK(typed->stats(runtime, &typed_stats) == NF_OK);
        CHECK(typed_stats.functions == 0 && typed_stats.results == 0 &&
              typed_stats.retained_payload_bytes == 0);
    }
    CHECK(events == rounds && tasks == rounds / 2);
}

int main(int argc, char **argv)
{
    if (argc > 2)
        return 2;
    if (argc == 2)
    {
        std::string_view count(argv[1]);
        auto result = std::from_chars(count.data(), count.data() + count.size(), rounds);
        if (result.ec != std::errc{} || result.ptr != count.data() + count.size() || rounds < 1 ||
            rounds > 100000)
            return 2;
    }
    if (nf_get_api(1, sizeof(nf_api), &core) != NF_OK ||
        nf_get_typed_api(1, sizeof(nf_typed_api), &typed) != NF_OK ||
        nf_get_jobs_api(1, sizeof(nf_jobs_api), &jobs) != NF_OK)
        return 1;
    std::cout << "Owner lifecycle rounds " << rounds << '\n';
    return run_tests();
}
