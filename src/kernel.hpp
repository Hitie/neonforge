#pragma once
#include <neonforge/api.h>
#include <neonforge/typed.h>
#include <neonforge/jobs.h>
namespace nf
{
const nf_api &kernel_api();
const nf_typed_api &typed_api();
const nf_jobs_api &jobs_api();
} // namespace nf
