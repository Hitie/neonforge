#include "script_host.hpp"
#include "test.hpp"
#include <fstream>
#include <neonforge/session.h>
#include <random>
const nf_api *core = nullptr;
const nf_typed_api *typed = nullptr;
const nf_session_api *sessions = nullptr;
nf_str text(std::string_view s) { return {s.data(), s.size()}; }
struct Fixture
{
    nf_runtime *runtime = nullptr;
    nf_token controller = 0;
    nf_context driver = 0;
    std::filesystem::path root;
    std::unique_ptr<nf::ScriptHost> scripts;
    Fixture(bool enabled = true, nf::ScriptLimits limits = {})
    {
        static unsigned serial = 0;
        root =
            std::filesystem::current_path() / ("script-session-test-" + std::to_string(++serial));
        std::filesystem::create_directories(root / "mods");
        auto data = (root / "data").generic_string();
        nf_runtime_options options{sizeof(options), 0, text(data)};
        CHECK(core->runtime_create(&options, &runtime) == NF_OK);
        CHECK(sessions->claim(runtime, &controller) == NF_OK);
        scripts = std::make_unique<nf::ScriptHost>(core, typed, runtime, limits,
                                                   enabled ? sessions : nullptr);
        file("");
    }
    ~Fixture()
    {
        scripts.reset();
        if (driver)
        {
            core->context_close(runtime, driver);
            core->context_release(runtime, driver);
        }
        sessions->end(runtime, controller);
        sessions->release(runtime, controller);
        core->runtime_destroy(runtime);
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }
    void file(std::string_view source)
    {
        std::ofstream(root / "mods/init.lua", std::ios::binary) << source;
    }
    void load(std::string id = "script.one")
    {
        if (!scripts->load(id, root / "mods", "init.lua"))
            throw std::runtime_error(scripts->error());
    }
    void run(std::string_view source, std::string_view id = "script.one")
    {
        if (!scripts->execute(id, source))
            throw std::runtime_error(scripts->error());
    }
    uint64_t begin()
    {
        uint64_t out = 0;
        CHECK(sessions->begin(runtime, controller, &out) == NF_OK);
        return out;
    }
    void end() { CHECK(sessions->end(runtime, controller) == NF_OK); }
    uint32_t pump()
    {
        uint32_t out = 0;
        CHECK(core->task_pump(runtime, 4096, &out) == NF_OK);
        return out;
    }
    nf_session_info info()
    {
        nf_session_info out{sizeof(out)};
        CHECK(sessions->info(runtime, &out) == NF_OK);
        return out;
    }
    void emit(std::string_view event)
    {
        CHECK(core->event_emit(runtime, scripts->context("script.one"), text(event), {}) == NF_OK);
    }
    void install_end();
};
nf_status NF_CALL end_session(nf_context, nf_context, const nf_value *, uint32_t, nf_value *out,
                              void *user)
{
    auto &f = *static_cast<Fixture *>(user);
    out->kind = NF_VALUE_I64;
    out->as.i64 = sessions->end(f.runtime, f.controller);
    return NF_OK;
}
void Fixture::install_end()
{
    CHECK(core->context_create(runtime, text("script.driver"), &driver) == NF_OK);
    nf_signature signature{sizeof(signature), NF_VALUE_I64, 0, 0, nullptr};
    nf_token token = 0;
    CHECK(typed->function_register(runtime, driver, text("driver.end"), &signature, end_session,
                                   this, &token) == NF_OK);
}
TEST(lua_session_optional_api_does_not_change_existing_callbacks)
{
    Fixture f(false);
    f.load();
    f.run(
        "assert(not nf.session.info().available); assert(nf.session.info().state=='unavailable'); "
        "assert(not pcall(nf.session.defer,function() end)); ordinary=0; nf.defer(function() "
        "ordinary=42 end)");
    CHECK(f.pump() == 1);
    f.run("assert(ordinary==42)");
}
TEST(lua_session_rejects_malformed_optional_tables)
{
    Fixture f;
    auto invalid = *sessions;
    invalid.struct_size = 0;
    rejects<std::invalid_argument>([&]
                                   { nf::ScriptHost host(core, typed, f.runtime, {}, &invalid); });
    invalid = *sessions;
    invalid.context_create = nullptr;
    rejects<std::invalid_argument>([&]
                                   { nf::ScriptHost host(core, typed, f.runtime, {}, &invalid); });
}
TEST(lua_session_info_is_read_only_and_idle_operations_are_catchable)
{
    Fixture f;
    f.load();
    f.run("local s=nf.session.info(); assert(s.available and s.state=='idle' and "
          "tostring(s.generation)=='0' and s.contexts==0); assert(not "
          "pcall(nf.session.on,'scope.event',function() end)); assert(not "
          "pcall(nf.session.export,'scope.fn','void',{},function() end)); assert(not "
          "pcall(nf.session.emit,'scope.event','')); assert(not pcall(nf.session.call,'missing'))");
    CHECK(f.info().contexts == 0 && f.scripts->healthy());
    CHECK(f.begin() == 1);
    f.run("assert(nf.session.info().state=='active' and "
          "tostring(nf.session.info().generation)=='1')");
    CHECK(f.info().contexts == 0);
}
TEST(lua_session_callbacks_and_typed_functions_use_owned_contexts)
{
    Fixture f;
    f.begin();
    f.file("events=0; tasks=0; nf.session.on('scope.event',function(p) assert(p=='original'); "
           "events=events+1 end); nf.session.defer(function() tasks=tasks+1 end); "
           "nf.session.export('scope.echo','utf8',{'utf8'},function(x) return x end)");
    f.load();
    CHECK(f.info().contexts == 1);
    f.run("nf.session.emit('scope.event','original'); assert(events==1); "
          "assert(nf.session.call('scope.echo','owned')=='owned'); "
          "assert(nf.session.signature('scope.echo').result=='utf8')");
    CHECK(f.pump() == 1);
    f.run("assert(tasks==1)");
    CHECK(f.scripts->stats("script.one").bindings == 2);
    f.end();
    CHECK(f.scripts->stats("script.one").bindings == 0);
    f.run("assert(not pcall(nf.call,'scope.echo','expired')); assert(events==1 and tasks==1)");
}
TEST(lua_session_end_cancels_pending_work_and_old_handles_do_not_revive)
{
    Fixture f;
    f.begin();
    f.load();
    f.run("scoped=0; ordinary=0; old_event=nf.session.on('scope.event',function() scoped=scoped+1 "
          "end); old_task=nf.session.defer(function() scoped=scoped+100 end); nf.defer(function() "
          "ordinary=ordinary+1 end); nf.on('scope.event',function() ordinary=ordinary+10 end)");
    f.end();
    CHECK(f.pump() == 1);
    f.emit("scope.event");
    f.run("assert(scoped==0 and ordinary==11); assert(not nf.off(old_event) and not "
          "nf.cancel(old_task))");
    CHECK(f.begin() == 2);
    f.run("fresh=nf.session.on('scope.event',function() scoped=scoped+1 end); assert(not "
          "nf.session.off(old_event)); nf.session.emit('scope.event',''); assert(scoped==1 and "
          "ordinary==21); assert(nf.session.off(fresh))");
}
TEST(lua_session_reclaims_closures_before_binding_limit_across_generations)
{
    Fixture f(true, {1048576, 100000, 4});
    f.load();
    for (unsigned i = 0; i < 300; ++i)
    {
        f.begin();
        f.run("nf.session.on('scope.event',function() end); nf.session.defer(function() end); "
              "nf.session.export('scope.value','i64',{},function() return 42 end)");
        CHECK(f.scripts->stats("script.one").bindings == 3);
        f.end();
    }
    CHECK(f.scripts->stats("script.one").bindings == 0 && f.scripts->healthy());
}
TEST(lua_session_nested_native_end_keeps_exported_string_alive_through_copy)
{
    Fixture f;
    f.begin();
    f.load();
    f.install_end();
    f.run("nf.session.export('scope.string','utf8',{},function() local "
          "s=string.rep('original',4096); assert(nf.call('driver.end')==13); "
          "assert(nf.session.info().state=='closing'); return s end); "
          "value=nf.call('scope.string'); assert(value==string.rep('original',4096)); assert(not "
          "pcall(nf.session.defer,function() end))");
    f.end();
    CHECK(f.scripts->stats("script.one").bindings == 0);
    f.begin();
    f.run("nf.session.export('scope.string','utf8',{},function() return 'next' end); "
          "assert(nf.call('scope.string')=='next')");
}
TEST(lua_session_scoped_call_cannot_publish_result_to_closed_caller)
{
    Fixture f;
    f.begin();
    f.load();
    f.install_end();
    f.run("nf.session.export('scope.string','utf8',{},function() "
          "assert(nf.call('driver.end')==13); nf.session.info(); return "
          "string.rep('original',1024) end); assert(not pcall(nf.session.call,'scope.string'))");
    f.end();
    nf_typed_stats stats{sizeof(stats)};
    CHECK(typed->stats(f.runtime, &stats) == NF_OK && !stats.results &&
          !stats.retained_payload_bytes);
}
TEST(lua_session_end_inside_event_skips_later_snapshot_and_retains_active_binding)
{
    Fixture f;
    f.begin();
    f.load();
    f.install_end();
    f.run(
        "later=0; first=nf.session.on('scope.event',function() assert(nf.call('driver.end')==13); "
        "assert(not nf.off(first)); assert(nf.session.info().state=='closing') end); "
        "nf.session.on('scope.event',function() later=later+1 end)");
    f.emit("scope.event");
    f.end();
    f.run("assert(later==0)");
    CHECK(f.scripts->stats("script.one").bindings == 0);
}
TEST(lua_session_self_removal_keeps_running_binding_valid)
{
    Fixture f;
    f.begin();
    f.load();
    f.run("calls=0; own=nf.session.on('scope.event',function() assert(nf.session.off(own)); "
          "assert(not nf.off(own)); nf.session.info(); calls=calls+1 end); "
          "nf.session.emit('scope.event',''); nf.session.emit('scope.event',''); assert(calls==1)");
    CHECK(f.scripts->stats("script.one").bindings == 0);
}
TEST(lua_session_fault_closes_both_scopes_without_faulting_other_mods)
{
    Fixture f;
    f.begin();
    f.load();
    f.load("script.two");
    f.run("nf.session.on('scope.event',function() error('scoped failure') end); "
          "nf.session.defer(function() error('must be cancelled') end)");
    CHECK(core->event_emit(f.runtime, f.scripts->context("script.two"), text("scope.event"), {}) ==
          NF_E_CALLBACK);
    CHECK(f.pump() == 0 && f.scripts->stats("script.one").faulted);
    f.run("assert(20+22==42)", "script.two");
    CHECK(f.scripts->unload("script.one"));
    f.end();
}
TEST(lua_session_reload_and_unload_remove_owned_context_and_registrations)
{
    Fixture f;
    f.begin();
    f.file("nf.session.on('scope.event',function() end); nf.session.defer(function() end)");
    f.load();
    CHECK(f.info().contexts == 1);
    CHECK(f.scripts->reload("script.one"));
    CHECK(f.info().contexts == 1 && f.scripts->stats("script.one").bindings == 2);
    CHECK(f.scripts->unload("script.one"));
    CHECK(f.info().contexts == 0 && f.pump() == 0);
    f.end();
}
TEST(lua_session_long_mod_ids_and_per_mod_contexts_remain_independent)
{
    Fixture f;
    f.begin();
    auto id = "script." + std::string(120, 'x');
    f.load(id);
    f.load();
    f.run("nf.session.on('scope.event',function() end)", id);
    f.run("nf.session.defer(function() end)");
    CHECK(f.info().contexts == 2);
    CHECK(f.scripts->unload(id) && f.info().contexts == 1);
    f.end();
    CHECK(f.scripts->stats("script.one").bindings == 0);
}
TEST(lua_session_task_end_skips_later_selected_tasks_and_preserves_unscoped_work)
{
    Fixture f;
    f.begin();
    f.load();
    f.install_end();
    f.run("scoped=0; ordinary=0; nf.session.defer(function() assert(nf.call('driver.end')==13); "
          "nf.session.info(); scoped=scoped+1 end); nf.session.defer(function() scoped=scoped+100 "
          "end); nf.defer(function() ordinary=ordinary+1 end)");
    CHECK(f.pump() == 2);
    f.end();
    f.run("assert(scoped==1 and ordinary==1)");
    CHECK(f.scripts->stats("script.one").bindings == 0);
}
TEST(lua_session_native_call_can_end_an_idle_callback_free_scope_without_stale_refs)
{
    Fixture f;
    f.begin();
    f.load();
    f.install_end();
    f.run("nf.session.on('scope.event',function() error('expired') end); assert(not "
          "pcall(nf.session.call,'driver.end')); assert(nf.session.info().state=='idle')");
    CHECK(f.scripts->stats("script.one").bindings == 0);
    f.begin();
    f.run("nf.session.defer(function() end)");
    CHECK(f.pump() == 1);
}
nf_status NF_CALL large_snapshot(nf_runtime *, nf_session_info *out)
{
    *out = {sizeof(*out), NF_SESSION_IDLE, 0, 0, UINT64_MAX};
    return NF_OK;
}
nf_status NF_CALL invalid_snapshot(nf_runtime *, nf_session_info *out)
{
    *out = {sizeof(*out), 99, 0, 0, 1};
    return NF_OK;
}
TEST(lua_session_snapshot_retains_full_width_generation_and_refuses_unknown_phases)
{
    Fixture f(false);
    auto table = *sessions;
    table.info = large_snapshot;
    f.scripts =
        std::make_unique<nf::ScriptHost>(core, typed, f.runtime, nf::ScriptLimits{}, &table);
    f.load();
    f.run("assert(tostring(nf.session.info().generation)=='18446744073709551615')");
    f.scripts.reset();
    table.info = invalid_snapshot;
    f.scripts =
        std::make_unique<nf::ScriptHost>(core, typed, f.runtime, nf::ScriptLimits{}, &table);
    CHECK(!f.scripts->load("script.one", f.root / "mods", "init.lua"));
    CHECK(f.scripts->error().find("session snapshot") != std::string::npos);
    f.scripts.reset();
}
TEST(lua_session_seeded_model_matches_binding_and_native_resource_counts)
{
    Fixture f(true, {1048576, 100000, 6});
    f.load();
    f.run("EH={}; TH={}; eventCalls=0; taskCalls=0");
    std::mt19937 random(1313231171);
    bool active = false, owned = false;
    uint64_t generation = 0;
    unsigned events = 0, tasks = 0, functions = 0, event_calls = 0, task_calls = 0;
    for (unsigned i = 0; i < 5000; ++i)
    {
        const auto action = random() % 9;
        if (action == 0 && !active)
        {
            CHECK(f.begin() == ++generation);
            active = true;
            f.run("EH={}; TH={}");
        }
        else if (action == 1 && active && events + tasks + functions < 6)
        {
            f.run("EH[#EH+1]=nf.session.on('scope.model',function() eventCalls=eventCalls+1 end)");
            ++events;
            owned = true;
        }
        else if (action == 2 && active && events + tasks + functions < 6)
        {
            f.run("TH[#TH+1]=nf.session.defer(function() taskCalls=taskCalls+1 end)");
            ++tasks;
            owned = true;
        }
        else if (action == 3 && active && !functions && events + tasks < 6)
        {
            f.run("nf.session.export('scope.model.fn','i64',{},function() return 42 end)");
            functions = 1;
            owned = true;
        }
        else if (action == 4 && active)
        {
            f.run("nf.session.emit('scope.model','')");
            event_calls += events;
            owned = true;
        }
        else if (action == 5 && active)
        {
            CHECK(f.pump() == tasks);
            task_calls += tasks;
            tasks = 0;
            f.run("TH={}");
        }
        else if (action == 6 && active)
        {
            f.end();
            active = false;
            owned = false;
            events = tasks = functions = 0;
        }
        else if (action == 7 && active && events)
        {
            f.run("assert(nf.off(table.remove(EH)))");
            --events;
        }
        else if (action == 8 && active && functions)
            f.run("assert(nf.call('scope.model.fn')==42)");
        CHECK(f.scripts->stats("script.one").bindings == events + tasks + functions);
        const auto info = f.info();
        CHECK(info.generation == generation && info.contexts == (owned ? 1u : 0u));
        CHECK(info.state == static_cast<uint32_t>(active ? NF_SESSION_ACTIVE : NF_SESSION_IDLE));
        nf_stats stats{sizeof(stats)};
        CHECK(core->stats(f.runtime, &stats) == NF_OK);
        CHECK(stats.contexts == (owned ? 2u : 1u) && stats.subscriptions == events &&
              stats.queued_tasks == tasks);
        nf_typed_stats typed_stats{sizeof(typed_stats)};
        CHECK(typed->stats(f.runtime, &typed_stats) == NF_OK);
        CHECK(typed_stats.functions == functions && !typed_stats.results &&
              !typed_stats.retained_payload_bytes);
    }
    f.run("assert(eventCalls==" + std::to_string(event_calls) +
          " and taskCalls==" + std::to_string(task_calls) + ")");
}
int main()
{
    if (nf_get_api(1, sizeof(nf_api), &core) != NF_OK ||
        nf_get_typed_api(1, sizeof(nf_typed_api), &typed) != NF_OK ||
        nf_get_session_api(1, sizeof(nf_session_api), &sessions) != NF_OK)
        return 1;
    return run_tests();
}
