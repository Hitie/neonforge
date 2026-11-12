#include <neonforge/typed.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static nf_str text(const char *value)
{
    nf_str result = {value, (uint64_t)strlen(value)};
    return result;
}
static nf_status NF_CALL echo(nf_context provider, nf_context caller, const nf_value *input,
                              uint32_t count, nf_value *output, void *user)
{
    (void)provider;
    (void)caller;
    (void)count;
    (void)user;
    *output = input[0];
    return NF_OK;
}
int main(void)
{
    const nf_api *core = NULL;
    const nf_typed_api *typed = NULL;
    nf_runtime *runtime = NULL;
    nf_context provider = 0, caller = 0;
    nf_token function = 0, result = 0;
    char *buffer = NULL;
    int status = 1;
    const char *source = "{\"type\":\"array\",\"element\":{\"type\":\"vector3\"},\"value\":[{"
                         "\"type\":\"vector3\",\"value\":[1,2,3]}]}";
    nf_runtime_options options = {sizeof(options), 0, {NULL, 0}};
    nf_capability capability = {0};
    uint32_t kind = NF_VALUE_DATA;
    nf_signature signature = {sizeof(signature), NF_VALUE_DATA, 1, 0, &kind};
    nf_value input = {0}, output = {0};
    uint64_t needed = 0;
    if (nf_get_api(1, sizeof(nf_api), &core) != NF_OK ||
        nf_get_typed_api(1, sizeof(nf_typed_api), &typed) != NF_OK)
        goto done;
    options.data_root = text("data/data-values-demo");
    if (core->runtime_create(&options, &runtime) != NF_OK)
        goto done;
    capability.struct_size = sizeof(capability);
    if (core->capability_query(runtime, text("nf.values.data"), &capability) != NF_OK ||
        !capability.implemented || capability.version < 1)
        goto done;
    if (core->context_create(runtime, text("example.data.provider"), &provider) != NF_OK ||
        core->context_create(runtime, text("example.data.caller"), &caller) != NF_OK)
        goto done;
    if (typed->function_register(runtime, provider, text("example.data.echo"), &signature, echo,
                                 NULL, &function) != NF_OK)
        goto done;
    input.struct_size = sizeof(input);
    input.kind = NF_VALUE_DATA;
    input.as.text = text(source);
    if (typed->function_invoke(runtime, caller, function, &input, 1, &result) != NF_OK)
        goto done;
    if (core->context_close(runtime, provider) != NF_OK ||
        core->context_release(runtime, provider) != NF_OK)
        goto done;
    provider = 0;
    output.struct_size = sizeof(output);
    if (typed->result_read(runtime, caller, result, &output, NULL, 0, &needed) != NF_E_BUFFER ||
        needed != strlen(source) + 1)
        goto done;
    buffer = (char *)malloc((size_t)needed);
    if (!buffer ||
        typed->result_read(runtime, caller, result, &output, buffer, needed, &needed) != NF_OK ||
        output.kind != NF_VALUE_DATA || output.as.text.size != strlen(source) ||
        memcmp(output.as.text.data, source, strlen(source)) != 0)
        goto done;
    puts(buffer);
    status = 0;
done:
    free(buffer);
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
