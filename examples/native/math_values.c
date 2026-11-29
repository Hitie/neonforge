#include <neonforge/typed.h>
#include <stdio.h>
#include <string.h>

_Static_assert(sizeof(nf_value) == 24, "value ABI size");
_Static_assert(sizeof(nf_typed_api) == 72, "typed API size");
_Static_assert(sizeof(nf_vector3) == 12, "vector component size");

static nf_str text(const char *value)
{
    nf_str result = {value, (uint64_t)strlen(value)};
    return result;
}
static nf_status NF_CALL twice(nf_context provider, nf_context caller, const nf_value *input,
                               uint32_t count, nf_value *output, void *user)
{
    (void)provider;
    (void)caller;
    (void)count;
    (void)user;
    output->kind = NF_VALUE_VECTOR3;
    output->as.vector3.x = input[0].as.vector3.x * 2;
    output->as.vector3.y = input[0].as.vector3.y * 2;
    output->as.vector3.z = input[0].as.vector3.z * 2;
    return NF_OK;
}
int main(void)
{
    const nf_api *core = NULL;
    const nf_typed_api *typed = NULL;
    nf_runtime *runtime = NULL;
    nf_context provider = 0, caller = 0;
    nf_token function = 0, result = 0;
    nf_runtime_options options = {sizeof(options), 0, {NULL, 0}};
    nf_capability capability = {0};
    uint32_t kind = NF_VALUE_VECTOR3;
    nf_signature signature = {sizeof(signature), NF_VALUE_VECTOR3, 1, 0, &kind};
    nf_value input = {0}, output = {0};
    uint64_t needed = 99;
    int status = 1;
    if (nf_get_api(1, sizeof(nf_api), &core) != NF_OK ||
        nf_get_typed_api(1, sizeof(nf_typed_api), &typed) != NF_OK)
        goto done;
    options.data_root = text("data/math-values-demo");
    if (core->runtime_create(&options, &runtime) != NF_OK)
        goto done;
    capability.struct_size = sizeof(capability);
    if (core->capability_query(runtime, text("nf.values.math"), &capability) != NF_OK ||
        !capability.implemented || capability.version < 1)
        goto done;
    if (core->context_create(runtime, text("example.math.provider"), &provider) != NF_OK ||
        core->context_create(runtime, text("example.math.caller"), &caller) != NF_OK)
        goto done;
    if (typed->function_register(runtime, provider, text("example.math.twice"), &signature, twice,
                                 NULL, &function) != NF_OK)
        goto done;
    input.struct_size = sizeof(input);
    input.kind = NF_VALUE_VECTOR3;
    input.as.vector3.x = 1;
    input.as.vector3.y = 2;
    input.as.vector3.z = 3;
    if (typed->function_invoke(runtime, caller, function, &input, 1, &result) != NF_OK)
        goto done;
    if (core->context_close(runtime, provider) != NF_OK ||
        core->context_release(runtime, provider) != NF_OK)
        goto done;
    provider = 0;
    output.struct_size = sizeof(output);
    if (typed->result_read(runtime, caller, result, &output, NULL, 0, &needed) != NF_OK ||
        needed != 0 || output.kind != NF_VALUE_VECTOR3 || output.as.vector3.x != 2 ||
        output.as.vector3.y != 4 || output.as.vector3.z != 6)
        goto done;
    printf("{\"vector3\":[%.9g,%.9g,%.9g]}\n", (double)output.as.vector3.x,
           (double)output.as.vector3.y, (double)output.as.vector3.z);
    status = 0;
done:
    if (runtime)
    {
        if (result)
            typed->result_release(runtime, caller, result);
        if (caller)
        {
            core->context_close(runtime, caller);
            core->context_release(runtime, caller);
        }
        if (provider)
        {
            core->context_close(runtime, provider);
            core->context_release(runtime, provider);
        }
        if (core->runtime_destroy(runtime) != NF_OK)
            status = 1;
    }
    return status;
}
