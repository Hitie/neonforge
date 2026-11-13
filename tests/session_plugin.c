#include <neonforge/jobs.h>
#include <neonforge/session.h>
#include <string.h>
#include <windows.h>
static const nf_api *api;
static const nf_jobs_api *jobs;
static const nf_session_api *session;
static nf_runtime *runtime;
static nf_context owner, scoped;
static volatile LONG started;
static nf_str text(const char *s)
{
    nf_str value = {s, strlen(s)};
    return value;
}
static nf_status NF_CALL work(nf_bytes input, const nf_job_cancel *cancel, nf_job_output *out,
                              void *user)
{
    DWORD elapsed = 0;
    (void)input;
    (void)out;
    (void)user;
    InterlockedExchange(&started, 1);
    while (elapsed++ < 6000)
    {
#ifndef NF_SESSION_HELD_WORKER
        if (jobs->cancel_requested(cancel))
            return NF_OK;
#else
        (void)cancel;
#endif
        Sleep(1);
    }
    return NF_OK;
}
static void NF_CALL complete(nf_context c, nf_token t, nf_status status, nf_bytes result,
                             void *user)
{
    (void)c;
    (void)t;
    (void)status;
    (void)result;
    (void)user;
    api->log(runtime, owner, 3, text("unexpected session completion"));
}
static void NF_CALL ready(nf_context c, const nf_event *event, void *user)
{
    nf_session_info info = {sizeof(info), 0, 0, 0, 0};
    (void)event;
    (void)user;
    if (session->info(runtime, &info) == NF_OK && info.state == NF_SESSION_ACTIVE &&
        info.contexts == 1)
        api->log(runtime, c, 1, text("session ready active"));
}
static void NF_CALL stop(void *user)
{
    nf_session_info info = {sizeof(info), 0, 0, 0, 0};
    (void)user;
    if (session->info(runtime, &info) == NF_OK && info.state == NF_SESSION_IDLE && !info.contexts &&
        api->context_release(runtime, scoped) == NF_E_HANDLE)
        api->log(runtime, owner, 1, text("session stop drained"));
    else
        api->log(runtime, owner, 3, text("session stop unsafe"));
}
__declspec(dllexport) nf_status NF_CALL nf_plugin_query(nf_plugin_info *out)
{
    if (!out || out->struct_size != sizeof(*out))
        return NF_E_ABI;
    out->abi_version = 1;
    out->id = text("org.neonforge.sessiontest");
    out->version_major = 0;
    out->version_minor = 1;
    out->version_patch = 0;
    out->reserved = 0;
    return NF_OK;
}
__declspec(dllexport) nf_status NF_CALL nf_plugin_start(const nf_api *a, nf_runtime *r,
                                                        nf_context c,
                                                        nf_plugin_lifecycle *lifecycle)
{
    nf_token token = 0;
    unsigned wait = 0;
    api = a;
    runtime = r;
    owner = c;
    lifecycle->stop = stop;
    if (nf_get_session_api(1, sizeof(*session), &session) != NF_OK ||
        nf_get_jobs_api(1, sizeof(*jobs), &jobs) != NF_OK)
        return NF_E_ABI;
    if (session->context_create(r, text("org.neonforge.sessiontest.work"), &scoped) != NF_OK)
        return NF_E_STATE;
    if (a->event_subscribe(r, c, text("nf.host.ready"), ready, NULL, &token) != NF_OK)
        return NF_E_STATE;
    if (jobs->submit(r, scoped, work, complete, NULL, (nf_bytes){NULL, 0}, 0, &token) != NF_OK)
        return NF_E_STATE;
    while (!InterlockedCompareExchange(&started, 0, 0) && wait++ < 2000)
        Sleep(1);
    if (!started)
        return NF_E_BUSY;
    api->log(runtime, owner, 1, text("session start owned"));
#ifdef NF_SESSION_FAIL_START
    return NF_E_STATE;
#else
    return NF_OK;
#endif
}
