#include <neonforge/session.h>
#include <stdio.h>
#include <string.h>
static nf_str text(const char *s)
{
    nf_str value = {s, strlen(s)};
    return value;
}
static void NF_CALL count(nf_context context, void *user)
{
    (void)context;
    ++*(unsigned *)user;
}
int main(void)
{
    const nf_api *api = NULL;
    const nf_session_api *session = NULL;
    nf_runtime_options options = {sizeof(options), 0, {"session-example-data", 20}};
    nf_runtime *runtime = NULL;
    nf_context owner = 0, old = 0;
    nf_token controller = 0, task = 0;
    nf_session_info info = {sizeof(info), 0, 0, 0, 0};
    nf_capability capability = {sizeof(capability), 0, 0, 0, 0, 0};
    uint64_t generation = 0;
    uint32_t ran = 0;
    unsigned callbacks = 0;
    if (nf_get_api(NF_ABI_VERSION, sizeof(*api), &api) != NF_OK ||
        nf_get_session_api(NF_SESSION_ABI_VERSION, sizeof(*session), &session) != NF_OK)
        return 1;
    if (api->runtime_create(&options, &runtime) != NF_OK)
        return 1;
    if (api->capability_query(runtime, text("nf.sessions"), &capability) != NF_OK ||
        !capability.implemented || capability.game_tested)
        return 1;
    if (session->claim(runtime, &controller) != NF_OK)
        return 1;
    if (session->begin(runtime, controller, &generation) != NF_OK || generation != 1)
        return 1;
    if (session->context_create(runtime, text("org.neonforge.session.example"), &owner) != NF_OK)
        return 1;
    old = owner;
    if (api->task_enqueue(runtime, owner, count, &callbacks, &task) != NF_OK)
        return 1;
    if (session->end(runtime, controller) != NF_OK || callbacks)
        return 1;
    if (api->context_close(runtime, old) != NF_E_HANDLE)
        return 1;
    if (session->begin(runtime, controller, &generation) != NF_OK || generation != 2)
        return 1;
    if (session->context_create(runtime, text("org.neonforge.session.example"), &owner) != NF_OK ||
        owner == old)
        return 1;
    if (api->task_enqueue(runtime, owner, count, &callbacks, &task) != NF_OK)
        return 1;
    if (api->task_pump(runtime, 4096, &ran) != NF_OK || ran != 1 || callbacks != 1)
        return 1;
    if (session->end(runtime, controller) != NF_OK || session->info(runtime, &info) != NF_OK ||
        info.contexts || info.state != NF_SESSION_IDLE)
        return 1;
    if (session->release(runtime, controller) != NF_OK || api->runtime_destroy(runtime) != NF_OK)
        return 1;
    puts(
        "{\"generations\":2,\"callbacks\":1,\"cancelled_pending_tasks\":1,\"remaining_contexts\":0,"
        "\"activation_authorized\":false,\"engine_adapter_ready\":false,\"game_tested\":false}");
    return 0;
}
