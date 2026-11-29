#include <neonforge/api.h>
#include <neonforge/bootstrap.h>
#include <neonforge/jobs.h>
#include <neonforge/session.h>
_Static_assert(sizeof(nf_session_api) == 56, "session table ABI width");
_Static_assert(sizeof(nf_session_info) == 24, "session info ABI width");
_Static_assert(sizeof(nf_bootstrap_api) == 64, "bootstrap table ABI width");
_Static_assert(sizeof(nf_bootstrap_info) == 48, "bootstrap info ABI width");
#include <neonforge/typed.h>
_Static_assert(sizeof(nf_job_output) == 32, "job output ABI width");
_Static_assert(sizeof(nf_job_stats) == 24, "job stats ABI width");
_Static_assert(sizeof(nf_jobs_api) == 48, "job table ABI width");
_Static_assert(sizeof(nf_context) == 8, "context ABI width");
_Static_assert(sizeof(nf_value) == 24, "typed value ABI width");
_Static_assert(sizeof(nf_signature) == 24, "typed signature ABI width");
int nf_c_header_compiles(const nf_api *api) { return api && api->abi_version == NF_ABI_VERSION; }
