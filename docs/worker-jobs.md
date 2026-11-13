# Native background jobs

For work that belongs to a standalone session, create its owner through the [session API](sessions.md). Session end requests cancellation across scoped owners without waiting, suppresses pending completions and requires busy contexts to drain before the next generation. Ordinary context closing and explicit job cancellation retain synchronous worker-drain behavior.

Include `neonforge/jobs.h` and negotiate `nf_get_jobs_api(NF_JOBS_ABI_VERSION, sizeof(nf_jobs_api), &jobs)`. The original C ABI and typed API keep their layouts. `nf.jobs` version 1 reports standalone implementation and offline testing; game testing remains false. Lua does not expose this extension.

Run `runtime/nf_jobs_example.exe` from the extracted SDK for the original C example. It copies an input value, computes on a worker, then delivers the result on the creating thread. Source is `examples/native/worker_jobs.c`; use C11 and link `lib/NeonForge.Core.lib` with `runtime/NeonForge.Core.dll` available beside the executable.

## Ownership and threading

Submit jobs from the runtime's creating thread with the owning context, work/completion callbacks, userdata, input bytes and result capacity. The runtime copies the input before returning. The token is cleared on submission failure. Two runtime-owned workers are started lazily on first submission.

Work receives copied input, a borrowed cancellation flag and zero-initialized output storage. Write into that storage and set `size`; keep its pointer, capacity, struct size and reserved fields unchanged. The flag and output descriptor are valid only within the work callback. `cancel_requested(NULL)` reports cancellation. All other jobs/runtime API methods belong on the creating thread and return `NF_E_THREAD` from workers. Do not wait for a main-thread callback while running a worker.

Work callbacks may run concurrently. Synchronize shared userdata explicitly, and keep game, UI and Lua state on their owning threads.

Pump completions with `jobs->pump(runtime, maximum, &ran)`. `maximum` is 0–4096. Completion order follows submission tokens among the jobs ready when pumping begins, without blocking behind unfinished jobs. New submissions wait for another pump. An earlier completion may cancel a later selected completion. A nested completion pump returns `NF_E_STATE`. Completion bytes are borrowed until the callback returns; copy them if needed later. Failed work carries an empty payload.

Work exceptions become `NF_E_CALLBACK` results. Invalid output descriptors become `NF_E_ARGUMENT` results; unknown status values become `NF_E_CALLBACK`. Completion exceptions are contained, counted in existing callback metrics and make the pump return `NF_E_CALLBACK`. Native pointer violations and arbitrary memory corruption are outside this boundary.

## Cancellation and shutdown

`cancel(runtime, owner, token)` requests cooperative stop, suppresses completion, waits for running work to return, and removes the job. Wrong owners return `NF_E_OWNER`; expired or already delivered tokens return `NF_E_HANDLE`. Queued work is removed without running. Callback code and userdata must remain alive until cancellation, completion or context close returns.

Context close requests cancellation for every owned job before waiting, removes pending completions and prevents new submissions. Release stays busy while a completion executes or jobs remain. Closing from a completion is supported; releasing that same context inside its callback returns `NF_E_BUSY`. A non-cooperative worker can hold cancellation/close indefinitely. No worker thread is forcibly terminated.

The standalone host pumps completions alongside deferred tasks; a finite `--ticks` run does not wait for every background result. It closes contexts before plugin stop and cancels unfinished work at shutdown. Additional contexts created by a plugin must also be closed/released. If ownership remains incomplete, the host reports failure and retains library mappings until process exit. Destroy runtimes explicitly before unloading the core DLL; DLL detach does not wait on worker threads.

Perform worker and lifecycle operations outside `DllMain`. Cancellation, context close and runtime destruction may wait for workers; calling them while holding the Windows loader lock can deadlock.

## Limits and accounting

| Item | Limit |
| --- | --- |
| Input / result capacity per job | 64 KiB each |
| Retained jobs per context / runtime | 64 / 256 |
| Reserved input and result bytes per runtime | 8 MiB |
| Worker threads per runtime | 2 |

`stats(runtime, owner, &stats)` reports queued, running and ready jobs plus their retained buffer bytes, including finished work awaiting a pump. Delivery or cancellation releases those scheduler reservations; completion payloads remain valid during the callback. The runtime bounds its own resources; native callback code can allocate or block independently.

These jobs are standalone native work. No game-thread dispatch, engine-call safety, hard real-time deadline or comparative performance advantage is established. See the [worker contract](design/worker-jobs.md).
