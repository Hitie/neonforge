#ifndef NEONFORGE_SESSION_H
#define NEONFORGE_SESSION_H
#include "api.h"
#ifdef __cplusplus
extern "C"
{
#endif
#define NF_SESSION_ABI_VERSION 1u
    enum
    {
        NF_SESSION_IDLE = 0,
        NF_SESSION_ACTIVE = 1,
        NF_SESSION_CLOSING = 2
    };
    typedef struct nf_session_info
    {
        uint32_t struct_size, state, contexts, reserved;
        uint64_t generation;
    } nf_session_info;
    typedef struct nf_session_api
    {
        uint32_t struct_size, abi_version;
        nf_status(NF_CALL *claim)(nf_runtime *, nf_token *controller);
        nf_status(NF_CALL *release)(nf_runtime *, nf_token controller);
        nf_status(NF_CALL *begin)(nf_runtime *, nf_token controller, uint64_t *generation);
        nf_status(NF_CALL *end)(nf_runtime *, nf_token controller);
        nf_status(NF_CALL *context_create)(nf_runtime *, nf_str id, nf_context *);
        nf_status(NF_CALL *info)(nf_runtime *, nf_session_info *);
    } nf_session_api;
    NF_EXPORT nf_status NF_CALL nf_get_session_api(uint32_t abi_version, uint32_t table_size,
                                                   const nf_session_api **out);
#ifdef __cplusplus
}
#endif
#endif
