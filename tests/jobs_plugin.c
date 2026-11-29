#include <neonforge/jobs.h>
#include <windows.h>
struct State
{
    const nf_jobs_api *api;
    HANDLE started;
    LONG completions;
};
__declspec(dllexport) nf_status NF_CALL worker(nf_bytes input, const nf_job_cancel *cancel,
                                               nf_job_output *output, void *user)
{
    struct State *state = (struct State *)user;
    (void)input;
    (void)output;
    SetEvent(state->started);
    while (!state->api->cancel_requested(cancel))
        Sleep(1);
    return NF_OK;
}
__declspec(dllexport) void NF_CALL completion(nf_context owner, nf_token job, nf_status status,
                                              nf_bytes result, void *user)
{
    struct State *state = (struct State *)user;
    (void)owner;
    (void)job;
    (void)status;
    (void)result;
    InterlockedIncrement(&state->completions);
}
