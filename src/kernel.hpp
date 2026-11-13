#pragma once
#include <neonforge/api.h>
#include <neonforge/jobs.h>
#include <neonforge/session.h>
#include <neonforge/typed.h>
namespace nf
{
const nf_api &kernel_api();
const nf_typed_api &typed_api();
const nf_jobs_api &jobs_api();
const nf_session_api &session_api();
} // namespace nf
