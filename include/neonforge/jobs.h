#ifndef NEONFORGE_JOBS_H
#define NEONFORGE_JOBS_H
#include "api.h"
#ifdef __cplusplus
extern "C"
{
#endif
#define NF_JOBS_ABI_VERSION 1u
    typedef struct nf_job_cancel nf_job_cancel;
    typedef struct nf_job_output
    {
        uint32_t struct_size, reserved;
        void *data;
        uint64_t capacity, size;
    } nf_job_output;
    typedef nf_status(NF_CALL *nf_job_work_fn)(nf_bytes input, const nf_job_cancel *,
                                               nf_job_output *, void *user);
    typedef void(NF_CALL *nf_job_complete_fn)(nf_context, nf_token, nf_status, nf_bytes result,
                                              void *user);
    typedef struct nf_job_stats
    {
        uint32_t struct_size, queued, running, ready;
        uint64_t retained_bytes;
    } nf_job_stats;
    typedef struct nf_jobs_api
    {
        uint32_t struct_size, abi_version;
        nf_status(NF_CALL *submit)(nf_runtime *, nf_context, nf_job_work_fn, nf_job_complete_fn,
                                   void *user, nf_bytes input, uint64_t result_capacity,
                                   nf_token *);
        nf_status(NF_CALL *cancel)(nf_runtime *, nf_context, nf_token);
        nf_status(NF_CALL *pump)(nf_runtime *, uint32_t maximum, uint32_t *ran);
        nf_status(NF_CALL *stats)(nf_runtime *, nf_context, nf_job_stats *);
        uint32_t(NF_CALL *cancel_requested)(const nf_job_cancel *);
    } nf_jobs_api;
    NF_EXPORT nf_status NF_CALL nf_get_jobs_api(uint32_t abi_version, uint32_t table_size,
                                                const nf_jobs_api **out);
#ifdef __cplusplus
}
#endif
#endif
