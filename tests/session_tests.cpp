#include "identity_source.hpp"
#include "test.hpp"
#include <atomic>
#include <chrono>
#include <filesystem>
#include <map>
#include <neonforge/jobs.h>
#include <neonforge/session.h>
#include <neonforge/typed.h>
#include <random>
#include <thread>
using namespace std::chrono_literals;
const nf_api *core;
const nf_jobs_api *jobs;
const nf_session_api *session;
const nf_typed_api *typed;
nf_str text(std::string_view s) { return {s.data(), s.size()}; }
template <class F> void until(F done)
{
    auto limit = std::chrono::steady_clock::now() + 4s;
    while (!done() && std::chrono::steady_clock::now() < limit)
        std::this_thread::sleep_for(1ms);
    CHECK(done());
}
struct Fixture
{
    nf_runtime *runtime = nullptr;
    nf_token controller = 0;
    nf_context global = 0;
    Fixture()
    {
        auto path = (std::filesystem::current_path() / "session-test-data").u8string();
        std::string root(reinterpret_cast<const char *>(path.data()), path.size());
        nf_runtime_options options{sizeof(options), 0, text(root)};
        CHECK(core->runtime_create(&options, &runtime) == NF_OK);
        CHECK(core->context_create(runtime, text("session.global"), &global) == NF_OK);
        CHECK(session->claim(runtime, &controller) == NF_OK);
    }
    ~Fixture()
    {
        if (global)
        {
            core->context_close(runtime, global);
            core->context_release(runtime, global);
        }
        if (controller)
        {
            for (unsigned i = 0; i < 5000 && session->end(runtime, controller) == NF_E_BUSY; ++i)
                std::this_thread::sleep_for(1ms);
            session->release(runtime, controller);
        }
        core->runtime_destroy(runtime);
    }
    uint64_t begin()
    {
        uint64_t generation = 0;
        CHECK(session->begin(runtime, controller, &generation) == NF_OK);
        return generation;
    }
    nf_context context(std::string_view name = "session.mod")
    {
        nf_context out = 0;
        CHECK(session->context_create(runtime, text(name), &out) == NF_OK);
        return out;
    }
    nf_session_info info()
    {
        nf_session_info out{sizeof(out)};
        CHECK(session->info(runtime, &out) == NF_OK);
        CHECK(out.reserved == 0);
        return out;
    }
};
void NF_CALL increment(nf_context, void *user) { ++*static_cast<unsigned *>(user); }
void NF_CALL event_increment(nf_context, const nf_event *, void *user)
{
    ++*static_cast<unsigned *>(user);
}
TEST(session_negotiates_separately_without_changing_core_table)
{
    const nf_session_api *out = reinterpret_cast<const nf_session_api *>(1);
    CHECK(nf_get_session_api(2, sizeof(*out), &out) == NF_E_ABI && !out);
    CHECK(nf_get_session_api(1, sizeof(*out) - 1, &out) == NF_E_ABI && !out);
    CHECK(nf_get_session_api(1, sizeof(*out), nullptr) == NF_E_ARGUMENT);
    Fixture f;
    nf_capability cap{sizeof(cap)};
    CHECK(core->capability_query(f.runtime, text("nf.sessions"), &cap) == NF_OK);
    CHECK(cap.version == 1 && cap.implemented && cap.offline_tested && !cap.game_tested);
    CHECK(core->capability_query(f.runtime, text("nf.game.lifecycle"), &cap) == NF_E_UNAVAILABLE);
}
TEST(session_identity_source_saturates_without_reusing_any_handle)
{
    nf::IdentitySource source(UINT64_MAX - 1);
    uint64_t out = 99;
    CHECK(source.take(out) && out == UINT64_MAX - 1);
    for (unsigned i = 0; i < 4; ++i)
        CHECK(!source.take(out) && !out);
    nf::IdentitySource invalid(0);
    CHECK(!invalid.take(out) && !out);
}
TEST(session_controller_is_unique_runtime_bound_and_required_for_destroy)
{
    Fixture f, other;
    nf_token out = 99;
    CHECK(session->claim(f.runtime, &out) == NF_E_CONFLICT && out == 0);
    CHECK(session->claim(f.runtime, nullptr) == NF_E_ARGUMENT);
    CHECK(session->release(f.runtime, other.controller) == NF_E_HANDLE);
    CHECK(session->end(f.runtime, 0) == NF_E_HANDLE);
    uint64_t generation = 99;
    CHECK(session->begin(f.runtime, other.controller, &generation) == NF_E_HANDLE && !generation);
    CHECK(core->context_close(f.runtime, f.global) == NF_OK);
    CHECK(core->context_release(f.runtime, f.global) == NF_OK);
    f.global = 0;
    CHECK(core->runtime_destroy(f.runtime) == NF_E_BUSY);
    auto old = f.controller;
    CHECK(session->release(f.runtime, old) == NF_OK);
    f.controller = 0;
    CHECK(session->release(f.runtime, old) == NF_E_HANDLE);
    CHECK(session->claim(f.runtime, &f.controller) == NF_OK && f.controller != old);
}
TEST(session_phase_edges_reset_outputs_and_preserve_generation)
{
    Fixture f;
    CHECK(f.info().state == NF_SESSION_IDLE && f.info().generation == 0);
    nf_context c = 99;
    CHECK(session->context_create(f.runtime, text("session.mod"), &c) == NF_E_STATE && !c);
    CHECK(session->end(f.runtime, f.controller) == NF_OK);
    CHECK(session->begin(f.runtime, f.controller, nullptr) == NF_E_ARGUMENT);
    CHECK(f.begin() == 1);
    uint64_t next = 99;
    CHECK(session->begin(f.runtime, f.controller, &next) == NF_E_STATE && !next);
    CHECK(session->release(f.runtime, f.controller) == NF_E_BUSY);
    CHECK(f.info().state == NF_SESSION_ACTIVE);
    CHECK(session->end(f.runtime, f.controller) == NF_OK);
    CHECK(f.info().generation == 1 && f.info().state == NF_SESSION_IDLE);
    CHECK(f.begin() == 2);
    CHECK(session->end(f.runtime, f.controller) == NF_OK);
    CHECK(session->release(f.runtime, f.controller) == NF_OK);
    CHECK(session->claim(f.runtime, &f.controller) == NF_OK);
    CHECK(f.begin() == 3);
}
TEST(session_rejects_wrong_thread_and_invalid_snapshots)
{
    Fixture f;
    nf_session_info bad{};
    CHECK(session->info(f.runtime, &bad) == NF_E_ARGUMENT);
    CHECK(session->info(f.runtime, nullptr) == NF_E_ARGUMENT);
    std::thread thread(
        [&]
        {
            nf_token token = 99;
            nf_context c = 99;
            uint64_t generation = 99;
            CHECK(session->claim(f.runtime, &token) == NF_E_THREAD && !token);
            CHECK(session->context_create(f.runtime, text("session.mod"), &c) == NF_E_THREAD && !c);
            CHECK(session->begin(f.runtime, f.controller, &generation) == NF_E_THREAD &&
                  !generation);
            CHECK(session->end(f.runtime, f.controller) == NF_E_THREAD);
            CHECK(session->release(f.runtime, f.controller) == NF_E_THREAD);
            CHECK(session->info(f.runtime, &bad) == NF_E_THREAD);
        });
    thread.join();
}
TEST(session_contexts_share_validation_limits_and_are_expired_after_end)
{
    Fixture f;
    f.begin();
    nf_context out = 99;
    CHECK(session->context_create(f.runtime, text("session.global"), &out) == NF_E_CONFLICT &&
          !out);
    CHECK(session->context_create(f.runtime, text("../bad"), &out) == NF_E_ARGUMENT && !out);
    CHECK(session->context_create(f.runtime, text("session.mod"), nullptr) == NF_E_ARGUMENT);
    auto old = f.context();
    for (unsigned i = 0; i < 1022; ++i)
        f.context("session.mod" + std::to_string(i));
    CHECK(f.info().contexts == 1023);
    CHECK(session->context_create(f.runtime, text("session.extra"), &out) == NF_E_LIMIT && !out);
    CHECK(session->end(f.runtime, f.controller) == NF_OK && f.info().contexts == 0);
    CHECK(core->context_close(f.runtime, old) == NF_E_HANDLE);
    f.begin();
    CHECK(f.context() != old);
}
TEST(session_end_preserves_runtime_contexts_and_cancels_owned_queues)
{
    Fixture f;
    f.begin();
    auto c = f.context();
    unsigned local = 0, global = 0;
    nf_token token = 0;
    CHECK(core->task_enqueue(f.runtime, c, increment, &local, &token) == NF_OK);
    CHECK(core->event_subscribe(f.runtime, c, text("session.event"), event_increment, &local,
                                &token) == NF_OK);
    CHECK(core->task_enqueue(f.runtime, f.global, increment, &global, &token) == NF_OK);
    CHECK(session->end(f.runtime, f.controller) == NF_OK);
    uint32_t ran = 0;
    CHECK(core->task_pump(f.runtime, 4096, &ran) == NF_OK && ran == 1 && global == 1);
    CHECK(core->event_emit(f.runtime, f.global, text("session.event"), {}) == NF_OK && !local);
    nf_stats stats{sizeof(stats)};
    CHECK(core->stats(f.runtime, &stats) == NF_OK);
    CHECK(stats.contexts == 1 && !stats.subscriptions && !stats.queued_tasks);
}
TEST(session_end_closes_all_consumers_before_releasing_any_provider)
{
    Fixture f;
    f.begin();
    auto a = f.context("session.first"), b = f.context("session.second");
    int table = 42;
    nf_token service = 0;
    nf_service acquired{};
    CHECK(core->service_publish(f.runtime, a, text("session.service"), 1, &table, sizeof(table),
                                &service) == NF_OK);
    CHECK(core->service_acquire(f.runtime, b, text("session.service"), 1, sizeof(table),
                                &acquired) == NF_OK);
    CHECK(session->end(f.runtime, f.controller) == NF_OK);
    CHECK(core->service_release(f.runtime, b, acquired.lease) == NF_E_HANDLE);
    nf_stats stats{sizeof(stats)};
    CHECK(core->stats(f.runtime, &stats) == NF_OK);
    CHECK(!stats.services && !stats.leases);
}
TEST(session_end_retains_externally_pinned_provider_until_retry)
{
    Fixture f;
    f.begin();
    auto c = f.context();
    int table = 42;
    nf_token token = 0;
    nf_service acquired{};
    CHECK(core->service_publish(f.runtime, c, text("session.service"), 1, &table, sizeof(table),
                                &token) == NF_OK);
    CHECK(core->service_acquire(f.runtime, f.global, text("session.service"), 1, sizeof(table),
                                &acquired) == NF_OK);
    CHECK(session->end(f.runtime, f.controller) == NF_E_BUSY);
    CHECK(f.info().state == NF_SESSION_CLOSING && f.info().contexts == 1 &&
          *static_cast<const int *>(acquired.table) == 42);
    nf_context out = 99;
    uint64_t generation = 99;
    CHECK(session->context_create(f.runtime, text("session.next"), &out) == NF_E_STATE && !out);
    CHECK(session->begin(f.runtime, f.controller, &generation) == NF_E_STATE && !generation);
    CHECK(core->task_enqueue(f.runtime, c, increment, nullptr, &token) == NF_E_STATE);
    CHECK(core->service_release(f.runtime, f.global, acquired.lease) == NF_OK);
    CHECK(session->end(f.runtime, f.controller) == NF_OK);
}
struct EndState
{
    Fixture *f;
    nf_status status = NF_OK;
    unsigned called = 0;
};
void NF_CALL end_task(nf_context, void *user)
{
    auto &s = *static_cast<EndState *>(user);
    ++s.called;
    s.status = session->end(s.f->runtime, s.f->controller);
}
void NF_CALL end_event(nf_context c, const nf_event *, void *user) { end_task(c, user); }
TEST(session_end_from_selected_task_preserves_executing_owner_and_skips_later_tasks)
{
    Fixture f;
    f.begin();
    auto a = f.context(), b = f.context("session.second");
    EndState state{&f};
    unsigned later = 0;
    nf_token token = 0;
    CHECK(core->task_enqueue(f.runtime, a, end_task, &state, &token) == NF_OK);
    CHECK(core->task_enqueue(f.runtime, b, increment, &later, &token) == NF_OK);
    uint32_t ran = 0;
    CHECK(core->task_pump(f.runtime, 4096, &ran) == NF_OK);
    CHECK(state.called == 1 && state.status == NF_E_BUSY && !later && f.info().contexts == 1);
    CHECK(session->end(f.runtime, f.controller) == NF_OK);
}
TEST(session_end_from_event_skips_removed_snapshot_and_keeps_executing_context)
{
    Fixture f;
    f.begin();
    auto a = f.context(), b = f.context("session.second");
    EndState state{&f};
    unsigned later = 0;
    nf_token token = 0;
    CHECK(core->event_subscribe(f.runtime, a, text("session.event"), end_event, &state, &token) ==
          NF_OK);
    CHECK(core->event_subscribe(f.runtime, b, text("session.event"), event_increment, &later,
                                &token) == NF_OK);
    CHECK(core->event_emit(f.runtime, f.global, text("session.event"), {}) == NF_OK);
    CHECK(state.called == 1 && state.status == NF_E_BUSY && !later);
    CHECK(session->end(f.runtime, f.controller) == NF_OK);
}
struct HeldWork
{
    std::atomic<unsigned> started{0};
    std::atomic<bool> release{false}, cancelled{false};
    unsigned completions = 0;
};
nf_status NF_CALL held_work(nf_bytes, const nf_job_cancel *cancel, nf_job_output *, void *user)
{
    auto &state = *static_cast<HeldWork *>(user);
    ++state.started;
    auto limit = std::chrono::steady_clock::now() + 3s;
    while (!state.release && std::chrono::steady_clock::now() < limit)
    {
        if (jobs->cancel_requested(cancel))
            state.cancelled = true;
        std::this_thread::sleep_for(1ms);
    }
    return NF_OK;
}
void NF_CALL held_complete(nf_context, nf_token, nf_status, nf_bytes, void *user)
{
    ++static_cast<HeldWork *>(user)->completions;
}
TEST(session_end_is_nonblocking_cancels_all_running_and_queued_jobs_and_drains_on_retry)
{
    HeldWork state;
    Fixture f;
    f.begin();
    auto a = f.context(), b = f.context("session.second");
    nf_token token = 0;
    for (auto c : {a, b, a, b})
        CHECK(jobs->submit(f.runtime, c, held_work, held_complete, &state, {}, 0, &token) == NF_OK);
    until([&] { return state.started == 2; });
    auto before = std::chrono::steady_clock::now();
    auto result = session->end(f.runtime, f.controller);
    auto elapsed = std::chrono::steady_clock::now() - before;
    state.release = true;
    CHECK(result == NF_E_BUSY && elapsed < 700ms);
    until([&] { return session->end(f.runtime, f.controller) == NF_OK; });
    uint32_t ran = 99;
    CHECK(jobs->pump(f.runtime, 4096, &ran) == NF_OK && !ran && !state.completions &&
          state.started == 2);
    CHECK(f.info().state == NF_SESSION_IDLE);
    f.begin();
    auto next = f.context();
    CHECK(next != a && next != b);
}
TEST(session_manual_context_release_and_repeated_generations_do_not_accumulate)
{
    Fixture f;
    for (uint64_t i = 1; i <= 512; ++i)
    {
        CHECK(f.begin() == i);
        auto c = f.context();
        CHECK(core->context_close(f.runtime, c) == NF_OK);
        CHECK(core->context_release(f.runtime, c) == NF_OK && f.info().contexts == 0);
        CHECK(session->end(f.runtime, f.controller) == NF_OK);
    }
    nf_stats stats{sizeof(stats)};
    CHECK(core->stats(f.runtime, &stats) == NF_OK);
    CHECK(stats.contexts == 1 && !stats.subscriptions && !stats.queued_tasks && !stats.services &&
          !stats.leases);
}
nf_status NF_CALL typed_value(nf_context, nf_context, const nf_value *, uint32_t, nf_value *out,
                              void *)
{
    out->kind = NF_VALUE_UTF8;
    out->as.text = text("original owned result");
    return NF_OK;
}
TEST(session_end_removes_typed_functions_and_owned_result_storage)
{
    Fixture f;
    f.begin();
    auto a = f.context(), b = f.context("session.second");
    nf_signature signature{sizeof(signature), NF_VALUE_UTF8, 0, 0, nullptr};
    nf_token function = 0, result = 0;
    CHECK(typed->function_register(f.runtime, a, text("session.function"), &signature, typed_value,
                                   nullptr, &function) == NF_OK);
    CHECK(typed->function_invoke(f.runtime, b, function, nullptr, 0, &result) == NF_OK);
    nf_typed_stats stats{sizeof(stats)};
    CHECK(typed->stats(f.runtime, &stats) == NF_OK);
    CHECK(stats.functions == 1 && stats.results == 1 && stats.retained_payload_bytes > 0);
    CHECK(session->end(f.runtime, f.controller) == NF_OK);
    CHECK(typed->stats(f.runtime, &stats) == NF_OK && !stats.functions && !stats.results &&
          !stats.retained_payload_bytes);
    CHECK(typed->result_release(f.runtime, f.global, result) == NF_E_HANDLE);
}
nf_status NF_CALL typed_end(nf_context, nf_context, const nf_value *, uint32_t, nf_value *out,
                            void *user)
{
    end_task(0, user);
    out->kind = NF_VALUE_I64;
    out->as.i64 = 42;
    return NF_OK;
}
TEST(session_end_from_typed_callback_does_not_publish_result_to_expired_caller)
{
    Fixture f;
    f.begin();
    auto a = f.context(), b = f.context("session.second");
    EndState state{&f};
    nf_signature signature{sizeof(signature), NF_VALUE_I64, 0, 0, nullptr};
    nf_token function = 0, result = 99;
    CHECK(typed->function_register(f.runtime, a, text("session.function"), &signature, typed_end,
                                   &state, &function) == NF_OK);
    CHECK(typed->function_invoke(f.runtime, b, function, nullptr, 0, &result) == NF_E_STATE &&
          !result);
    CHECK(state.called == 1 && state.status == NF_E_BUSY);
    CHECK(session->end(f.runtime, f.controller) == NF_OK);
}
TEST(session_end_requests_cancellation_for_every_running_owner_before_returning)
{
    HeldWork first, second;
    Fixture f;
    f.begin();
    auto a = f.context(), b = f.context("session.second");
    nf_token token = 0;
    CHECK(jobs->submit(f.runtime, a, held_work, held_complete, &first, {}, 0, &token) == NF_OK);
    CHECK(jobs->submit(f.runtime, b, held_work, held_complete, &second, {}, 0, &token) == NF_OK);
    until([&] { return first.started == 1 && second.started == 1; });
    CHECK(session->end(f.runtime, f.controller) == NF_E_BUSY);
    until([&] { return first.cancelled && second.cancelled; });
    first.release = true;
    second.release = true;
    until([&] { return session->end(f.runtime, f.controller) == NF_OK; });
    CHECK(!first.completions && !second.completions);
}
TEST(session_end_discards_ready_work_and_preserves_runtime_owned_workers)
{
    HeldWork local, global;
    Fixture f;
    f.begin();
    auto c = f.context();
    nf_token token = 0;
    local.release = true;
    CHECK(jobs->submit(f.runtime, c, held_work, held_complete, &local, {}, 0, &token) == NF_OK);
    CHECK(jobs->submit(f.runtime, f.global, held_work, held_complete, &global, {}, 0, &token) ==
          NF_OK);
    until(
        [&]
        {
            nf_job_stats stats{sizeof(stats)};
            CHECK(jobs->stats(f.runtime, c, &stats) == NF_OK);
            return stats.ready == 1 && global.started == 1;
        });
    CHECK(session->end(f.runtime, f.controller) == NF_OK && !global.cancelled);
    global.release = true;
    until(
        [&]
        {
            uint32_t ran = 0;
            CHECK(jobs->pump(f.runtime, 4096, &ran) == NF_OK);
            return global.completions == 1;
        });
    CHECK(!local.completions);
}
TEST(session_seeded_model_matches_context_generation_and_queue_accounting)
{
    unsigned callbacks = 0, expected_callbacks = 0;
    Fixture f;
    std::map<nf_context, unsigned> pending;
    uint64_t generation = 0;
    bool active = false;
    std::mt19937 random(1313231171);
    for (unsigned i = 0; i < 25000; ++i)
    {
        switch (random() % 7)
        {
        case 0:
        {
            uint64_t next = 99;
            CHECK(session->begin(f.runtime, f.controller, &next) == (active ? NF_E_STATE : NF_OK));
            if (active)
                CHECK(!next);
            else
            {
                active = true;
                CHECK(next == ++generation);
            }
            break;
        }
        case 1:
            if (active && pending.size() < 64)
                pending.emplace(f.context("session.model" + std::to_string(i)), 0);
            else if (!active)
            {
                nf_context out = 99;
                CHECK(session->context_create(f.runtime, text("session.inactive"), &out) ==
                          NF_E_STATE &&
                      !out);
            }
            break;
        case 2:
            if (!pending.empty())
            {
                auto entry = pending.begin();
                std::advance(entry, random() % pending.size());
                nf_token token = 0;
                CHECK(core->task_enqueue(f.runtime, entry->first, increment, &callbacks, &token) ==
                      NF_OK);
                ++entry->second;
            }
            break;
        case 3:
        {
            uint32_t expected = 0, ran = 0;
            for (auto &[c, count] : pending)
            {
                (void)c;
                expected += count;
                count = 0;
            }
            expected_callbacks += expected;
            CHECK(core->task_pump(f.runtime, 4096, &ran) == NF_OK && ran == expected);
            CHECK(callbacks == expected_callbacks);
            break;
        }
        case 4:
            CHECK(session->end(f.runtime, f.controller) == NF_OK);
            active = false;
            pending.clear();
            break;
        case 5:
            if (!pending.empty())
            {
                auto c = pending.begin()->first;
                CHECK(core->context_close(f.runtime, c) == NF_OK);
                CHECK(core->context_release(f.runtime, c) == NF_OK);
                pending.erase(c);
            }
            break;
        default:
            break;
        }
        const auto info = f.info();
        CHECK(info.generation == generation && info.contexts == pending.size());
        CHECK(info.state == static_cast<uint32_t>(active ? NF_SESSION_ACTIVE : NF_SESSION_IDLE));
        nf_stats stats{sizeof(stats)};
        CHECK(core->stats(f.runtime, &stats) == NF_OK);
        unsigned expected = 0;
        for (const auto &[c, count] : pending)
        {
            (void)c;
            expected += count;
        }
        CHECK(stats.contexts == pending.size() + 1 && stats.queued_tasks == expected);
    }
}
nf_status NF_CALL immediate_work(nf_bytes, const nf_job_cancel *, nf_job_output *, void *)
{
    return NF_OK;
}
void NF_CALL end_completion(nf_context c, nf_token, nf_status, nf_bytes, void *user)
{
    end_task(c, user);
}
TEST(session_end_from_completion_skips_later_selected_jobs_and_retains_callback_storage)
{
    Fixture f;
    f.begin();
    auto a = f.context(), b = f.context("session.second");
    EndState state{&f};
    HeldWork later;
    nf_token token = 0;
    CHECK(jobs->submit(f.runtime, a, immediate_work, end_completion, &state, {}, 0, &token) ==
          NF_OK);
    CHECK(jobs->submit(f.runtime, b, immediate_work, held_complete, &later, {}, 0, &token) ==
          NF_OK);
    until(
        [&]
        {
            nf_job_stats first{sizeof(first)}, second{sizeof(second)};
            CHECK(jobs->stats(f.runtime, a, &first) == NF_OK);
            CHECK(jobs->stats(f.runtime, b, &second) == NF_OK);
            return first.ready == 1 && second.ready == 1;
        });
    uint32_t ran = 0;
    CHECK(jobs->pump(f.runtime, 4096, &ran) == NF_OK && ran == 1);
    CHECK(state.called == 1 && state.status == NF_E_BUSY && !later.completions);
    CHECK(session->end(f.runtime, f.controller) == NF_OK);
}
int main()
{
    if (nf_get_api(1, sizeof(nf_api), &core) != NF_OK ||
        nf_get_jobs_api(1, sizeof(nf_jobs_api), &jobs) != NF_OK ||
        nf_get_session_api(1, sizeof(nf_session_api), &session) != NF_OK ||
        nf_get_typed_api(1, sizeof(nf_typed_api), &typed) != NF_OK)
        return 1;
    return run_tests();
}
