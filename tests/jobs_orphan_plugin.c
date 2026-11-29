#include <neonforge/jobs.h>
#include <string.h>
#include <windows.h>
static const nf_jobs_api *jobs;
static nf_status NF_CALL work(nf_bytes input, const nf_job_cancel *cancel, nf_job_output *output,
                              void *user)
{
    (void)input;
    (void)output;
    (void)user;
    while (!jobs->cancel_requested(cancel))
        Sleep(1);
    return NF_OK;
}
static void NF_CALL complete(nf_context context, nf_token job, nf_status status, nf_bytes result,
                             void *user)
{
    (void)context;
    (void)job;
    (void)status;
    (void)result;
    (void)user;
}
__declspec(dllexport) nf_status NF_CALL nf_plugin_query(nf_plugin_info *out)
{
    static const char id[] = "org.neonforge.jobs.orphan";
    if (!out || out->struct_size != sizeof(*out))
        return NF_E_ARGUMENT;
    out->abi_version = 1;
    out->id.data = id;
    out->id.size = sizeof(id) - 1;
    out->version_major = 0;
    out->version_minor = 1;
    out->version_patch = 0;
    out->reserved = 0;
    return NF_OK;
}
__declspec(dllexport) nf_status NF_CALL nf_plugin_start(const nf_api *api, nf_runtime *runtime,
                                                        nf_context context,
                                                        nf_plugin_lifecycle *lifecycle)
{
    static const char id[] = "org.neonforge.jobs.detached";
    nf_context detached = 0;
    nf_token job = 0;
    (void)context;
    (void)lifecycle;
    if (nf_get_jobs_api(1, sizeof(*jobs), &jobs) != NF_OK)
        return NF_E_ABI;
    if (api->context_create(runtime, (nf_str){id, sizeof(id) - 1}, &detached) != NF_OK)
        return NF_E_STATE;
    return jobs->submit(runtime, detached, work, complete, NULL, (nf_bytes){NULL, 0}, 0, &job);
}
