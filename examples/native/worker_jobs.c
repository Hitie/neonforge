#include <inttypes.h>
#include <neonforge/jobs.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
struct Result
{
    uint64_t answer;
    DWORD thread;
};
struct State
{
    uint64_t answer;
    DWORD main_thread, worker_thread;
    int done, correct_thread;
    nf_status status;
};
static nf_str text(const char *s)
{
    nf_str result = {s, strlen(s)};
    return result;
}
static nf_status NF_CALL calculate(nf_bytes input, const nf_job_cancel *cancel, nf_job_output *out,
                                   void *user)
{
    uint64_t value = 0;
    struct Result result;
    (void)cancel;
    (void)user;
    if (input.size != sizeof(value) || out->capacity < sizeof(result))
        return NF_E_ARGUMENT;
    memcpy(&value, input.data, sizeof(value));
    if (value > UINT64_MAX / 2)
        return NF_E_LIMIT;
    memset(&result, 0, sizeof(result));
    result.answer = value * 2;
    result.thread = GetCurrentThreadId();
    memcpy(out->data, &result, sizeof(result));
    out->size = sizeof(result);
    return NF_OK;
}
static void NF_CALL finished(nf_context owner, nf_token job, nf_status status, nf_bytes data,
                             void *user)
{
    struct State *state = (struct State *)user;
    struct Result result;
    (void)owner;
    (void)job;
    state->done = 1;
    state->status = status;
    state->correct_thread = GetCurrentThreadId() == state->main_thread;
    if (status == NF_OK && data.size == sizeof(result))
    {
        memcpy(&result, data.data, sizeof(result));
        state->answer = result.answer;
        state->worker_thread = result.thread;
    }
}
int main(void)
{
    const nf_api *core = NULL;
    const nf_jobs_api *jobs = NULL;
    nf_runtime *runtime = NULL;
    nf_context owner = 0;
    nf_token job = 0;
    nf_runtime_options options;
    struct State state;
    uint64_t input = 21;
    ULONGLONG start;
    int result = 1;
    memset(&options, 0, sizeof(options));
    memset(&state, 0, sizeof(state));
    state.main_thread = GetCurrentThreadId();
    options.struct_size = sizeof(options);
    options.data_root = text("data/jobs-demo");
    if (nf_get_api(1, sizeof(*core), &core) != NF_OK ||
        nf_get_jobs_api(1, sizeof(*jobs), &jobs) != NF_OK)
        return 1;
    if (core->runtime_create(&options, &runtime) != NF_OK)
        return 1;
    if (core->context_create(runtime, text("org.neonforge.jobs.example"), &owner) != NF_OK)
        goto cleanup;
    if (jobs->submit(runtime, owner, calculate, finished, &state, (nf_bytes){&input, sizeof(input)},
                     sizeof(struct Result), &job) != NF_OK)
        goto cleanup;
    input = 999;
    start = GetTickCount64();
    while (!state.done && GetTickCount64() - start < 5000)
    {
        uint32_t ran = 0;
        if (jobs->pump(runtime, 8, &ran) != NF_OK)
            goto cleanup;
        if (!state.done)
            Sleep(1);
    }
    if (state.done && state.status == NF_OK && state.answer == 42 && state.correct_thread &&
        state.worker_thread != state.main_thread)
    {
        printf(
            "{\"answer\":%" PRIu64
            ",\"completion_on_main_thread\":true,\"work_off_thread\":true,\"game_tested\":false}\n",
            state.answer);
        result = 0;
    }
cleanup:
    if (owner)
    {
        if (core->context_close(runtime, owner) != NF_OK)
            return 1;
        if (core->context_release(runtime, owner) != NF_OK)
            return 1;
    }
    if (core->runtime_destroy(runtime) != NF_OK)
        return 1;
    return result;
}
