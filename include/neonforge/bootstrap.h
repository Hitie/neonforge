#ifndef NEONFORGE_BOOTSTRAP_H
#define NEONFORGE_BOOTSTRAP_H
#include "api.h"
#ifdef NF_BUILD_BOOTSTRAP
#define NF_BOOTSTRAP_EXPORT __declspec(dllexport)
#else
#define NF_BOOTSTRAP_EXPORT __declspec(dllimport)
#endif
#ifdef __cplusplus
extern "C"
{
#endif
#define NF_BOOTSTRAP_ABI_VERSION 1u
    typedef uint64_t nf_bootstrap_token;
    enum
    {
        NF_BOOTSTRAP_DETACHED = 0,
        NF_BOOTSTRAP_STARTING = 1,
        NF_BOOTSTRAP_ATTACHED = 2,
        NF_BOOTSTRAP_STOPPING = 3,
        NF_BOOTSTRAP_BLOCKED = 4
    };
    typedef nf_status(NF_CALL *nf_frame_fn)(void *user, uint64_t frame);
    typedef struct nf_frame_route
    {
        nf_frame_fn callback;
        void *user;
    } nf_frame_route;
    typedef struct nf_bootstrap_host
    {
        uint32_t struct_size, abi_version;
        void *user;
        nf_status(NF_CALL *ready)(void *, uint32_t *ready);
        nf_status(NF_CALL *read_route)(void *, nf_frame_route *);
        nf_status(NF_CALL *exchange_route)(void *, const nf_frame_route *expected,
                                           const nf_frame_route *replacement);
    } nf_bootstrap_host;
    typedef struct nf_bootstrap_options
    {
        uint32_t struct_size, reserved;
        nf_str data_root, expected_image_sha256;
    } nf_bootstrap_options;
    typedef struct nf_bootstrap_frame
    {
        uint32_t struct_size, reserved;
        uint64_t frame;
    } nf_bootstrap_frame;
    typedef struct nf_bootstrap_info
    {
        uint32_t struct_size, state, route_installed, reserved;
        uint64_t frames, errors;
        nf_runtime *runtime;
        nf_context context;
    } nf_bootstrap_info;
    typedef struct nf_bootstrap_api
    {
        uint32_t struct_size, abi_version;
        nf_status(NF_CALL *image_identity)(char *, uint64_t capacity, uint64_t *needed);
        nf_status(NF_CALL *create)(const nf_bootstrap_options *, const nf_bootstrap_host *,
                                   nf_bootstrap_token *);
        nf_status(NF_CALL *start)(nf_bootstrap_token);
        nf_status(NF_CALL *stop)(nf_bootstrap_token);
        nf_status(NF_CALL *info)(nf_bootstrap_token, nf_bootstrap_info *);
        nf_status(NF_CALL *release)(nf_bootstrap_token);
        nf_status(NF_CALL *last_error)(nf_bootstrap_token, char *, uint64_t capacity,
                                       uint64_t *needed);
    } nf_bootstrap_api;
    typedef nf_status(NF_CALL *nf_get_bootstrap_api_fn)(uint32_t, uint32_t,
                                                        const nf_bootstrap_api **);
    NF_BOOTSTRAP_EXPORT nf_status NF_CALL nf_get_bootstrap_api(uint32_t abi, uint32_t size,
                                                               const nf_bootstrap_api **out);
#ifdef __cplusplus
}
#endif
#endif
