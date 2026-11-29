#include "script_host.hpp"
#include "test.hpp"
#include <fstream>
#include <thread>

const nf_api *core = nullptr;
const nf_typed_api *typed = nullptr;
nf_str span(std::string_view s) { return {s.data(), s.size()}; }
struct Fixture
{
    nf_runtime *runtime = nullptr;
    std::filesystem::path root;
    std::unique_ptr<nf::ScriptHost> scripts;
    Fixture(nf::ScriptLimits limits = {})
    {
        static int serial = 0;
        root = std::filesystem::current_path() / ("script-test-" + std::to_string(++serial));
        std::filesystem::create_directories(root / "mods");
        auto data = (root / "data").generic_string();
        nf_runtime_options opts{sizeof(opts), 0, span(data)};
        CHECK(core->runtime_create(&opts, &runtime) == NF_OK);
        scripts = std::make_unique<nf::ScriptHost>(core, typed, runtime, limits);
        file("init.lua", "");
    }
    void file(std::string_view name, std::string_view source)
    {
        auto path = root / "mods" / name;
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << source;
    }
    bool load(std::string id = "script.one", std::string entry = "init.lua")
    {
        return scripts->load(std::move(id), root / "mods", std::move(entry));
    }
    ~Fixture()
    {
        scripts.reset();
        core->runtime_destroy(runtime);
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
};
TEST(script_globals_and_libraries_are_isolated)
{
    Fixture f;
    CHECK(f.load("script.one") && f.load("script.two"));
    CHECK(f.scripts->execute(
        "script.one",
        "private_value=42; assert(io==nil and os==nil and debug==nil and package==nil and "
        "coroutine==nil and load==nil and dofile==nil); assert(type(pcall)=='function')"));
    CHECK(f.scripts->execute("script.two", "assert(private_value==nil); private_value=9"));
    CHECK(f.scripts->execute("script.one", "assert(private_value==42)"));
}
TEST(script_errors_are_attributed_and_do_not_fault_other_mods)
{
    Fixture f;
    CHECK(f.load("script.one") && f.load("script.two"));
    CHECK(!f.scripts->execute("script.one", "error('fixture failure')"));
    CHECK(f.scripts->error().find("script.one") != std::string::npos);
    CHECK(f.scripts->stats("script.one").faulted);
    CHECK(f.scripts->execute("script.two", "assert(20+22==42)"));
}
TEST(script_instruction_limit_cannot_be_caught_with_pcall)
{
    Fixture f({1048576, 10000, 32});
    CHECK(f.load());
    CHECK(!f.scripts->execute("script.one",
                              "while true do pcall(function() for i=1,100 do end end) end"));
    CHECK(f.scripts->stats("script.one").faulted);
    CHECK(f.scripts->error().find("instruction") != std::string::npos);
}
TEST(script_memory_failure_is_contained)
{
    Fixture f({262144, 100000, 32});
    CHECK(f.load());
    CHECK(!f.scripts->execute("script.one",
                              "local t={} while true do t[#t+1]=string.rep('x',10000) end"));
    CHECK(f.scripts->stats("script.one").peak_bytes <= 262144);
    CHECK(f.scripts->stats("script.one").faulted);
}
TEST(script_modules_are_local_cached_and_reject_path_escape)
{
    Fixture f;
    f.file("helper.lua", "module_loads=(module_loads or 0)+1; return {answer=42}");
    CHECK(f.load());
    if (!f.scripts->execute("script.one",
                            "assert(require('helper').answer==42); "
                            "assert(require('helper').answer==42 and module_loads==1); assert(not "
                            "pcall(require,'../escape')); assert(not pcall(require,'missing'))"))
        throw std::runtime_error(f.scripts->error());
}
TEST(script_typed_calls_round_trip_full_width_integers)
{
    Fixture f;
    f.file("provider.lua", "nf.export('script.echo','u64',{'u64'},function(x) return x end); "
                           "nf.export('script.signed','i64',{'i64'},function(x) return x end)");
    CHECK(f.load("script.provider", "provider.lua") && f.load("script.consumer"));
    CHECK(f.scripts->execute("script.consumer",
                             "local n=nf.u64('18446744073709551615'); "
                             "assert(tostring(nf.call('script.echo',n))=='18446744073709551615'); "
                             "assert(nf.call('script.signed',math.mininteger)==math.mininteger); "
                             "local s=nf.signature('script.echo'); assert(s.result=='u64' and "
                             "s.arguments[1]=='u64'); assert(not pcall(nf.call,'script.echo',42)); "
                             "assert(not pcall(nf.u64,'18446744073709551616'))"));
    nf_typed_stats stats{sizeof(stats)};
    CHECK(typed->stats(f.runtime, &stats) == NF_OK && stats.results == 0);
}
TEST(script_module_instruction_limit_escapes_protected_require)
{
    Fixture f({1048576, 10000, 32});
    f.file("expensive.lua", "local total=0; for i=1,10000000 do total=total+i end; return total");
    CHECK(f.load());
    CHECK(!f.scripts->execute("script.one", "pcall(require,'expensive')"));
    CHECK(f.scripts->stats("script.one").faulted);
}
TEST(script_callbacks_self_remove_cancel_and_share_exact_settings)
{
    Fixture f;
    CHECK(f.load());
    CHECK(f.scripts->execute(
        "script.one",
        "hits=0; local token; token=nf.on('script.event',function(payload) "
        "assert(payload=='a\\0b'); hits=hits+1; nf.off(token) end); "
        "nf.emit('script.event','a\\0b'); nf.emit('script.event','a\\0b'); assert(hits==1); local "
        "t=nf.defer(function() error('cancelled task ran') end); nf.cancel(t); nf.defer(function() "
        "nf.settings_write('answer','{\"answer\":42}') end)"));
    uint32_t ran = 0;
    CHECK(core->task_pump(f.runtime, 20, &ran) == NF_OK && ran == 1);
    CHECK(f.scripts->execute("script.one", "assert(nf.settings_read('answer')=='{\"answer\":42}'); "
                                           "assert(nf.settings_read('missing')==nil)"));
    CHECK(f.scripts->stats("script.one").bindings == 0);
}
TEST(script_native_result_is_released_when_lua_allocation_fails)
{
    Fixture f({262144, 100000, 32});
    nf_context provider = 0;
    CHECK(core->context_create(f.runtime, span("script.native"), &provider) == NF_OK);
    struct Payload
    {
        std::string bytes = std::string(1048576, 'x');
        int calls = 0;
    } payload;
    auto callback = +[](nf_context, nf_context, const nf_value *, uint32_t, nf_value *out,
                        void *user) -> nf_status
    {
        auto &data = *static_cast<Payload *>(user);
        ++data.calls;
        out->kind = NF_VALUE_BYTES;
        out->as.bytes = {data.bytes.data(), data.bytes.size()};
        return NF_OK;
    };
    nf_signature signature{sizeof(signature), NF_VALUE_BYTES, 0, 0, nullptr};
    nf_token fn = 0;
    CHECK(typed->function_register(f.runtime, provider, span("script.large"), &signature, callback,
                                   &payload, &fn) == NF_OK);
    CHECK(f.load());
    CHECK(
        f.scripts->execute("script.one", "local ok=pcall(nf.call,'script.large'); assert(not ok)"));
    CHECK(!f.scripts->stats("script.one").faulted);
    CHECK(payload.calls == 1);
    nf_typed_stats stats{sizeof(stats)};
    CHECK(typed->stats(f.runtime, &stats) == NF_OK && stats.results == 0 &&
          stats.retained_payload_bytes == 0);
    CHECK(core->context_close(f.runtime, provider) == NF_OK &&
          core->context_release(f.runtime, provider) == NF_OK);
}
TEST(script_reload_reclaims_old_callbacks_and_preserves_settings)
{
    Fixture f;
    f.file("init.lua",
           "nf.on('script.tick',function() nf.settings_write('answer','{\"answer\":42}') end); "
           "nf.defer(function() end); nf.export('script.once','void',{},function() end)");
    CHECK(f.load());
    CHECK(f.scripts->execute("script.one", "nf.settings_write('before_reload','{\"kept\":true}')"));
    for (int i = 0; i < 100; ++i)
    {
        CHECK(f.scripts->reload("script.one"));
        CHECK(f.scripts->stats("script.one").bindings == 3);
        CHECK(f.scripts->stats("script.one").memory_bytes <= 1048576);
        nf_typed_stats typed_stats{sizeof(typed_stats)};
        CHECK(typed->stats(f.runtime, &typed_stats) == NF_OK && typed_stats.functions == 1 &&
              typed_stats.results == 0 && typed_stats.retained_payload_bytes == 0);
        CHECK(f.scripts->execute("script.one",
                                 "assert(nf.settings_read('before_reload')=='{\"kept\":true}')"));
        nf_stats stats{sizeof(stats)};
        CHECK(core->stats(f.runtime, &stats) == NF_OK && stats.contexts == 1 &&
              stats.subscriptions == 1 && stats.queued_tasks == 1);
    }
    CHECK(f.scripts->execute(
        "script.one",
        "nf.emit('script.tick',''); assert(nf.settings_read('answer')=='{\"answer\":42}')"));
    CHECK(f.scripts->unload("script.one"));
    nf_stats stats{sizeof(stats)};
    CHECK(core->stats(f.runtime, &stats) == NF_OK && stats.contexts == 0 &&
          stats.subscriptions == 0 && stats.queued_tasks == 0);
}
TEST(script_host_rejects_incompatible_api_tables)
{
    Fixture f;
    auto incompatible = *typed;
    incompatible.abi_version = 99;
    rejects([&] { nf::ScriptHost host(core, &incompatible, f.runtime); });
    auto bad_core = *core;
    bad_core.abi_version = 99;
    rejects([&] { nf::ScriptHost host(&bad_core, typed, f.runtime); });
}
TEST(script_binding_limits_and_callback_fault_cleanup)
{
    Fixture f({1048576, 1000000, 2});
    CHECK(f.load());
    CHECK(f.scripts->execute(
        "script.one",
        "for i=1,1000 do local h=nf.on('script.churn',function() end); assert(nf.off(h)); "
        "assert(not nf.off(h)) end; local a=nf.defer(function() end); local b=nf.defer(function() "
        "end); assert(not pcall(nf.defer,function() end)); nf.cancel(a); nf.cancel(b); "
        "nf.on('script.fail',function() error('callback fixture') end)"));
    CHECK(!f.scripts->execute("script.one", "nf.emit('script.fail','')"));
    nf_stats stats{sizeof(stats)};
    CHECK(core->stats(f.runtime, &stats) == NF_OK && stats.subscriptions == 0 &&
          stats.queued_tasks == 0);
    CHECK(f.scripts->stats("script.one").faulted);
}
TEST(script_callbacks_keep_nested_state_and_typed_validation)
{
    Fixture f;
    CHECK(f.load());
    CHECK(f.scripts->execute(
        "script.one",
        "nf.export('script.text','utf8',{'utf8'},function(x) return x end); "
        "nf.export('script.float','f64',{'f64'},function(x) return x end); "
        "assert(nf.call('script.text','a\\0b')=='a\\0b'); "
        "assert(nf.call('script.float',42)==42.0); assert(not "
        "pcall(nf.call,'script.float',math.maxinteger)); assert(not "
        "pcall(nf.call,'script.text','\\255')); count=0; nf.on('script.nested',function() "
        "count=count+1; if count<4 then nf.emit('script.nested','') end end); "
        "nf.emit('script.nested',''); assert(count==4)"));
}
TEST(script_kind_names_reject_embedded_nul)
{
    Fixture f;
    CHECK(f.load());
    CHECK(f.scripts->execute(
        "script.one",
        "assert(not pcall(nf.export,'script.badkind','void\\0extra',{},function() end))"));
}
TEST(script_initialization_oom_and_bytecode_are_contained)
{
    Fixture f({65536, 100000, 32});
    f.file("large.lua", "value='" + std::string(100000, 'x') + "'");
    CHECK(!f.load("script.large", "large.lua"));
    CHECK(f.scripts->stats("script.large").faulted &&
          f.scripts->stats("script.large").peak_bytes <= 65536);
    CHECK(f.scripts->unload("script.large"));
    f.file("binary.lua", std::string("\x1bLua", 4));
    CHECK(!f.load("script.binary", "binary.lua"));
}
TEST(script_host_rejects_calls_from_other_threads)
{
    Fixture f;
    CHECK(f.load());
    bool rejected = false;
    std::thread other(
        [&]
        {
            try
            {
                f.scripts->execute("script.one", "error('must not run')");
            }
            catch (const std::runtime_error &)
            {
                rejected = true;
            }
        });
    other.join();
    CHECK(rejected && f.scripts->execute("script.one", "assert(true)"));
}
TEST(script_error_reports_the_most_recent_failed_operation)
{
    Fixture f;
    CHECK(f.load("script.a") && f.load("script.b"));
    CHECK(!f.scripts->execute("script.a", "error('first')"));
    CHECK(!f.scripts->execute("script.b", "error('second')"));
    CHECK(f.scripts->error().find("script.b") != std::string::npos);
    CHECK(!f.load("script.missing", "missing.lua"));
    CHECK(f.scripts->error().find("script.missing") != std::string::npos);
}
TEST(script_protected_calls_preserve_results_and_error_handlers)
{
    Fixture f;
    CHECK(f.load());
    CHECK(f.scripts->execute(
        "script.one",
        "local ok,a,b,c=pcall(function(x) return x,nil,7 end,42); assert(ok and a==42 and b==nil "
        "and c==7); local good,x,y=xpcall(function(a,b) return a,b end,error,4,5); assert(good and "
        "x==4 and y==5); local good,message=xpcall(function() error('marker') end,function(e) "
        "return 'handled:'..e end); assert(not good and string.find(message,'handled:') and "
        "string.find(message,'marker'))"));
}
TEST(script_relative_root_is_stable_after_working_directory_changes)
{
    Fixture f;
    f.file("helper.lua", "return 42");
    auto old = std::filesystem::current_path();
    struct Restore
    {
        std::filesystem::path p;
        ~Restore() { std::filesystem::current_path(p); }
    } restore{old};
    CHECK(f.scripts->load("script.relative", std::filesystem::relative(f.root / "mods", old),
                          "init.lua"));
    std::filesystem::create_directories(f.root / "other");
    std::filesystem::current_path(f.root / "other");
    CHECK(f.scripts->execute("script.relative", "assert(require('helper')==42)"));
    CHECK(f.scripts->reload("script.relative"));
}

TEST(script_structured_values_round_trip_owned_typed_arrays)
{
    Fixture f;
    f.file("provider.lua", "nf.export('script.data','data',{'data'},function(x) return x end)");
    CHECK(f.load("script.provider", "provider.lua") && f.load("script.consumer"));
    CHECK(f.scripts->execute("script.consumer", R"lua(
      local descriptor = {type='array',element={type='vector3'},value={{type='vector3',value={1,2,3}}}}
      local original = nf.data_value(descriptor)
      descriptor.value[1].value[1] = 999
      local returned = nf.call('script.data', original)
      assert(nf.data_value(original)~=original)
      assert(not pcall(function() original.value=1 end))
      assert(not pcall(nf.call,'script.data',descriptor))
      local copy = nf.data_table(returned)
      assert(copy.type=='array' and copy.value[1].value[1]==1 and copy.value[1].value[3]==3)
      copy.value[1].value[1]=888
      assert(nf.data_table(original).value[1].value[1]==1)
      local exact = nf.data_value({type='u64',value='18446744073709551615'})
      assert(nf.data_table(nf.call('script.data',exact)).value=='18446744073709551615')
      assert(nf.data_json(nf.data_value(nf.data_json(original)))==nf.data_json(original))
      assert(not pcall(nf.data_value,{type='vector3',value={1,2}}))
      assert(not pcall(nf.data_value,{type='array',element={type='u64'},value={{type='i64',value='1'}}}))
      local signature=nf.signature('script.data'); assert(signature.result=='data' and signature.arguments[1]=='data')
    )lua"));
    nf_typed_stats stats{sizeof(stats)};
    CHECK(typed->stats(f.runtime, &stats) == NF_OK && stats.results == 0 &&
          stats.retained_payload_bytes == 0);
}

TEST(script_data_values_enforce_table_domains_and_bounds)
{
    Fixture f;
    CHECK(f.load());
    if (!f.scripts->execute("script.one", R"lua(
      local cases={
        {type='vector2',value={1,2}}, {type='vector4',value={1,2,3,4}},
        {type='quaternion',value={0,0,0,1}}, {type='color',value={0,128,255,255}},
        {type='enum',enum_type='Original.Rarity',value='Rare'},
        {type='array',element={type='vector3'},value={}},
        {type='i64',value=math.mininteger}, {type='u64',value=nf.u64('18446744073709551615')},
        {type='id',value='18446744073709551615'}, {type='f64',value=1.25},
        {type='resource',value='original/mesh.nf'}, {type='localization',value='Original.Greeting'},
        {type='name',value='Original'}, {type='bool',value=true}, {type='string',value='a\0b'}
      }
      for _,descriptor in ipairs(cases) do
        local value=nf.data_value(descriptor)
        assert(nf.data_table(value).type==descriptor.type)
        assert(nf.data_json(nf.data_value(nf.data_json(value)))==nf.data_json(value))
      end
      assert(nf.data_table(nf.data_value(cases[7])).value=='-9223372036854775808')
      assert(nf.data_table(nf.data_value(cases[8])).value=='18446744073709551615')
      assert(not pcall(nf.data_value,{type='vector3',value={[1]=1,[3]=3}}))
      assert(not pcall(nf.data_value,{type='vector2',value={1,2,extra=3}}))
      assert(not pcall(nf.data_value,{type='vector2',value={1,math.maxinteger}}))
      assert(not pcall(nf.data_value,{type='color',value={1,2,3,256}}))
      assert(not pcall(nf.data_value,{type='bool',value=1}))
      assert(not pcall(nf.data_value,{type='u64',value=-1}))
      assert(not pcall(nf.data_value,{type='i64',value=1.5}))
      assert(not pcall(nf.data_value,{type='f64',value=math.huge}))
      assert(not pcall(nf.data_value,{type='string',value='\255'}))
      assert(not pcall(nf.data_value,{type='string',value=string.rep('x',1048576)}))
      assert(not pcall(nf.data_value,{type='bool',value=true,extra=1}))
      assert(not pcall(nf.data_table,{}))
      local cycle={type='array',value={}}; cycle.element=cycle
      assert(not pcall(nf.data_value,cycle))
      local many={}; for i=1,4097 do many[i]={type='bool',value=true} end
      assert(not pcall(nf.data_value,{type='array',element={type='bool'},value=many}))
      local child=nf.data_value({type='vector3',value={1,2,3}})
      assert(nf.data_table(nf.data_value({type='array',element={type='vector3'},value={child}})).value[1].value[3]==3)
    )lua"))
        throw std::runtime_error(f.scripts->error());
}
TEST(script_data_result_is_released_when_userdata_allocation_fails)
{
    Fixture f({65536, 100000, 32});
    CHECK(f.load());
    nf_context native = 0;
    CHECK(core->context_create(f.runtime, span("native.data"), &native) == NF_OK);
    std::string source = "{\"type\":\"string\",\"value\":\"" + std::string(100000, 'x') + "\"}";
    nf_signature signature{sizeof(signature), NF_VALUE_DATA, 0, 0, nullptr};
    auto callback = +[](nf_context, nf_context, const nf_value *, uint32_t, nf_value *out,
                        void *user) -> nf_status
    {
        const auto &text = *static_cast<std::string *>(user);
        out->kind = NF_VALUE_DATA;
        out->as.text = span(text);
        return NF_OK;
    };
    nf_token function = 0;
    CHECK(typed->function_register(f.runtime, native, span("native.data"), &signature, callback,
                                   &source, &function) == NF_OK);
    CHECK(!f.scripts->execute("script.one", "nf.call('native.data')"));
    nf_typed_stats stats{sizeof(stats)};
    CHECK(typed->stats(f.runtime, &stats) == NF_OK && stats.results == 0 &&
          stats.retained_payload_bytes == 0);
    CHECK(core->context_close(f.runtime, native) == NF_OK &&
          core->context_release(f.runtime, native) == NF_OK);
}

TEST(script_data_call_churn_releases_results_and_contexts)
{
    Fixture f;
    CHECK(f.load());
    if (!f.scripts->execute("script.one", R"lua(
      nf.export('script.data.churn','data',{'data'},function(x) return x end)
      for i=1,2000 do
        local value=nf.data_value({type='vector3',value={i,i+1,i+2}})
        assert(nf.data_table(nf.call('script.data.churn',value)).value[3]==i+2)
      end
    )lua"))
        throw std::runtime_error(f.scripts->error());
    nf_typed_stats stats{sizeof(stats)};
    CHECK(typed->stats(f.runtime, &stats) == NF_OK && stats.functions == 1 && stats.results == 0 &&
          stats.retained_payload_bytes == 0);
    CHECK(f.scripts->unload("script.one"));
    CHECK(typed->stats(f.runtime, &stats) == NF_OK && stats.functions == 0 && stats.results == 0 &&
          stats.retained_payload_bytes == 0);
    nf_stats runtime_stats{sizeof(runtime_stats)};
    CHECK(core->stats(f.runtime, &runtime_stats) == NF_OK && runtime_stats.contexts == 0 &&
          runtime_stats.subscriptions == 0 && runtime_stats.queued_tasks == 0);
}

TEST(script_inline_math_values_round_trip_without_json)
{
    Fixture f;
    CHECK(f.load());
    if (!f.scripts->execute("script.one", R"lua(
      nf.export('script.vector','vector3',{'vector3'},function(value) return value end)
      local input=nf.vector3(1,2,3)
      local result=nf.call('script.vector',input)
      assert(result.kind=='vector3' and result.x==1 and result.y==2 and result.z==3)
      local x,y,z=nf.components(result); assert(x==1 and y==2 and z==3)
      assert(not pcall(function() result.x=9 end))
      assert(not pcall(nf.vector3,1,2,math.huge))
      assert(not pcall(nf.call,'script.vector',nf.vector2(1,2)))
    )lua"))
        throw std::runtime_error(f.scripts->error());
    nf_typed_stats stats{sizeof(stats)};
    CHECK(typed->stats(f.runtime, &stats) == NF_OK && stats.results == 0 &&
          stats.retained_payload_bytes == 0);
}

TEST(script_inline_math_integer_conversion_rounds_from_exact_integer)
{
    Fixture f;
    CHECK(f.load());
    if (!f.scripts->execute("script.one", R"lua(
      local rounded=nf.vector3(9223371761976868863,0,0)
      assert(rounded.x==9223371487098961920)
    )lua"))
        throw std::runtime_error(f.scripts->error());
}

TEST(script_inline_math_constructors_components_and_bounds)
{
    Fixture f;
    CHECK(f.load());
    if (!f.scripts->execute("script.one", R"lua(
      local v2=nf.vector2(1,2); assert(v2.kind=='vector2' and v2.x==1 and v2.y==2)
      assert(select('#',nf.components(v2))==2)
      local v4=nf.vector4(1,2,3,4); assert(v4.kind=='vector4' and v4.w==4)
      local q=nf.quaternion(1,2,3,4); assert(q.kind=='quaternion' and q.w==4 and q~=v4)
      local c=nf.color(0,128,255,255); assert(c.kind=='color' and c.r==0 and c.g==128 and c.b==255 and c.a==255)
      local r,g,b,a=nf.components(c); assert(r==0 and g==128 and b==255 and a==255)
      assert(c==nf.color(0,128,255,255) and c~=nf.color(1,128,255,255))
      assert(nf.vector3(-0.0,2,3)==nf.vector3(0.0,2,3))
      assert(nf.vector3(1,2,3)~=nf.u64('1'))
      assert(math.abs(nf.vector3(1.1,0,0).x-1.1)<0.000001)
      assert(nf.vector3(1e-100,0,0).x==0)
      assert(not pcall(nf.vector2,1))
      assert(not pcall(nf.vector2,1,2,3))
      assert(not pcall(nf.vector3,'1',2,3))
      assert(not pcall(nf.vector3,3.5e38,0,0))
      assert(not pcall(nf.vector3,0/0,0,0))
      assert(not pcall(nf.color,0,0,0,256))
      assert(not pcall(nf.color,0,0,0,1.5))
      assert(not pcall(nf.components,{}))
      assert(not pcall(function() return v2.z end))
      assert(not pcall(function() return c.x end))
      assert(not pcall(function() return c[''] end))
      assert(not pcall(function() v4.w=0 end))
      for _,kind in ipairs({'vector2','vector3','vector4','quaternion','color'}) do
        nf.export('script.math.'..kind,kind,{kind},function(x) return x end)
      end
      assert(nf.call('script.math.vector2',v2)==v2)
      assert(nf.call('script.math.vector4',v4)==v4)
      assert(nf.call('script.math.quaternion',q)==q)
      assert(nf.call('script.math.color',c)==c)
      local signature=nf.signature('script.math.vector4'); assert(signature.result=='vector4' and signature.arguments[1]=='vector4')
      assert(not pcall(nf.call,'script.math.vector4',q))
      for i=1,2000 do assert(nf.call('script.math.vector2',nf.vector2(i,i+1)).y==i+1) end
    )lua"))
        throw std::runtime_error(f.scripts->error());
    nf_typed_stats stats{sizeof(stats)};
    CHECK(typed->stats(f.runtime, &stats) == NF_OK && stats.results == 0 &&
          stats.retained_payload_bytes == 0);
    CHECK(f.scripts->unload("script.one"));
    CHECK(typed->stats(f.runtime, &stats) == NF_OK && stats.functions == 0 && stats.results == 0);
}

int main()
{
    if (nf_get_api(1, sizeof(nf_api), &core) != NF_OK ||
        nf_get_typed_api(1, sizeof(nf_typed_api), &typed) != NF_OK)
        return 1;
    return run_tests();
}
