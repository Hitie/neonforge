#define NF_BUILD_CORE
#include <neonforge/typed.h>
#ifdef NF_FAIL_CONTEXT
static nf_status NF_CALL create(const nf_runtime_options *, nf_runtime **out)
{
    *out = reinterpret_cast<nf_runtime *>(1);
    return NF_OK;
}
static nf_status NF_CALL destroy(nf_runtime *)
{
#ifdef NF_FAIL_DESTROY_ONCE
    static bool refused = false;
    if (!refused)
    {
        refused = true;
        return NF_E_BUSY;
    }
#endif
    return NF_OK;
}
static nf_status NF_CALL context_create(nf_runtime *, nf_str, nf_context *) { return NF_E_IO; }
static nf_status NF_CALL context_end(nf_runtime *, nf_context) { return NF_OK; }
static nf_status NF_CALL enqueue(nf_runtime *, nf_context, nf_task_fn, void *, nf_token *)
{
    return NF_E_UNAVAILABLE;
}
static nf_status NF_CALL pump(nf_runtime *, uint32_t, uint32_t *) { return NF_E_UNAVAILABLE; }
static nf_status NF_CALL register_function(nf_runtime *, nf_context, nf_str, const nf_signature *,
                                           nf_native_fn, void *, nf_token *)
{
    return NF_E_UNAVAILABLE;
}
static nf_status NF_CALL invoke(nf_runtime *, nf_context, nf_token, const nf_value *, uint32_t,
                                nf_token *)
{
    return NF_E_UNAVAILABLE;
}
static nf_status NF_CALL read_result(nf_runtime *, nf_context, nf_token, nf_value *, void *,
                                     uint64_t, uint64_t *)
{
    return NF_E_UNAVAILABLE;
}
static nf_status NF_CALL release_result(nf_runtime *, nf_context, nf_token)
{
    return NF_E_UNAVAILABLE;
}
static nf_status NF_CALL stats(nf_runtime *, nf_stats *out)
{
    *out = {};
    out->struct_size = sizeof(*out);
    return NF_OK;
}
#endif
static nf_status NF_CALL typed_stats(nf_runtime *, nf_typed_stats *out)
{
    *out = {};
    out->struct_size = sizeof(*out);
    return NF_OK;
}
extern "C" NF_EXPORT nf_status NF_CALL nf_get_api(uint32_t version, uint32_t size,
                                                  const nf_api **out)
{
#ifndef NF_FAIL_CONTEXT
    (void)version;
    (void)size;
    *out = nullptr;
    return NF_E_ABI;
#else
    if (version != 1 || size != sizeof(nf_api))
        return NF_E_ABI;
    static const nf_api table = []
    {
        nf_api a{};
        a.struct_size = sizeof(a);
        a.abi_version = 1;
        a.runtime_create = create;
#ifdef NF_PARTIAL_TABLE
        a.runtime_create = nullptr;
#endif
        a.runtime_destroy = destroy;
        a.context_create = context_create;
        a.context_close = context_end;
        a.context_release = context_end;
        a.task_enqueue = enqueue;
        a.task_pump = pump;
        a.stats = stats;
        return a;
    }();
    *out = &table;
    return NF_OK;
#endif
}
extern "C" NF_EXPORT nf_status NF_CALL nf_get_typed_api(uint32_t version, uint32_t size,
                                                        const nf_typed_api **out)
{
    if (version != 1 || size != sizeof(nf_typed_api))
        return NF_E_ABI;
    static const nf_typed_api table = []
    {
        nf_typed_api a{};
        a.struct_size = sizeof(a);
        a.abi_version = 1;
        a.stats = typed_stats;
#ifdef NF_FAIL_CONTEXT
        a.function_register = register_function;
        a.function_invoke = invoke;
        a.result_read = read_result;
        a.result_release = release_result;
#endif
        return a;
    }();
    *out = &table;
    return NF_OK;
}
