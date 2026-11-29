# Standalone session ownership

The `nf.sessions` capability adds session-scoped contexts to the standalone native runtime. Include `neonforge/session.h` and negotiate `nf_get_session_api(NF_SESSION_ABI_VERSION, sizeof(nf_session_api), &table)`. ABI version 1 requires the exact table size; failed negotiation clears the output. Existing Core, typed and jobs table layouts are unchanged.

This is an ownership boundary driven by an original host. It does not observe a game session, certify engine readiness or enable engine capabilities.

## Controller and generations

`claim(runtime, &controller)` creates one opaque controller token for that runtime. A second claim returns `NF_E_CONFLICT`. The runtime cannot be destroyed while its controller is retained. Only the matching controller can begin/end sessions or release control; stale, zero and foreign tokens return `NF_E_HANDLE`. All operations run on the runtime's creating thread.

| Operation | Required state | Result |
| --- | --- | --- |
| `begin` | Idle | Active, with the next nonzero generation |
| `context_create` | Active | A context owned by that generation |
| `end` | Active or Closing | Closes owned contexts; Idle when all are released |
| `end` | Idle | Success, preserving the last generation |
| `release` | Idle | Invalidates the controller token |

`begin` during Active/Closing returns `NF_E_STATE`; `release` during either returns `NF_E_BUSY`. Failed creation/begin calls clear their output. Generations remain monotonic across controller release/reclaim within one runtime, and exhaustion returns `NF_E_LIMIT` without wrapping. Core handles also stop allocating permanently at exhaustion instead of reusing an identity. A controller coordinates trusted native callers; it is not a security boundary against arbitrary native code.

`info` requires a correctly sized `nf_session_info` and reports the phase, generation and count of unreleased session contexts. The generation remains the most recent value while Idle. No historical contexts or per-generation logs are retained by this API.

## Scoped work and cleanup

`context_create(runtime, id, &context)` shares the names, uniqueness checks and 1,024-total-context limit of ordinary Core context creation. It adds a session lifetime tag. Use an independent dotted identity such as `org.example.mod.session`; it does not inherit a parent context. Ordinary Core contexts remain runtime-scoped and survive session end.

Use scoped contexts with the existing events, tasks, services, typed functions/results, settings and worker APIs. `end` closes every scoped context before attempting to release any provider. Closing removes subscriptions and queued tasks, withdraws typed functions/results and service publication, releases consumer leases, and requests cancellation for each owner's jobs. Queued/ready worker results are discarded. A selected task/event/job snapshot cannot call a removed owner later. Settings files retain their existing persistence behavior.

Session end never waits for a native worker function to return. It returns `NF_E_BUSY` while an owned callback is executing, a worker is running or an external consumer still holds a provider lease. Closing remains visible and another generation cannot start. Release external leases, allow cooperative workers/callbacks to return, then retry `end`. Already releasable contexts may have expired during a busy result; the remaining count describes contexts still retained. End from an owned callback retains that callback's context until a later retry.

Keep callback code, native allocations, worker user data and leased service tables alive until work/leases have drained. An end request is not permission to free them. Successful end proves that scoped Core resources have retired; it cannot account for unmanaged threads, pointers or allocations outside these APIs. Ordinary Core `context_close` and jobs `cancel` retain their existing synchronous worker-drain behavior. Explicitly closing/releasing a scoped context is also supported.

The standalone `neonforge run` host claims/begins before loading plugin DLLs. Existing preflight, query/start and `nf.host.ready` ordering remains intact. Shutdown requests scoped cancellation, closes normal mod contexts to release cross-scope leases, then retries session end for up to two seconds. Only a drained session permits plugin stop callbacks to free their state. If work or a lease remains, shutdown reports failure and retains native modules through process exit. The deadline bounds the new session-drain loop; ordinary context cleanup and arbitrary plugin callbacks are not time-limited by it.

## Example and evidence

Lua packages can use the explicit [session namespace](lua-sessions.md) without resetting their ordinary globals or runtime registrations. Native controller and engine-readiness boundaries remain unchanged.

Run `runtime/nf_session_example.exe` from the SDK, or compile `examples/native/session_cycle.c` as C11 against the supplied Core import library. It starts two original generations, cancels a pending task in the first, rejects its expired context and runs work in the second. Its fixed report contains aggregate counts and disabled activation/Game/engine flags.

Native tests cover controller negotiation/identity/thread rules, phase failures, exact context limits, provider leases, selected callbacks, typed results, running/queued/ready jobs and repeated generations. Real DLL fixtures exercise normal startup, partial failure and a worker that ignores cancellation. Extracted-package checks rebuild/run the original C example. These establish standalone ownership behavior only; engine initialization, saves/menus, real session transitions and engine-thread routing remain unqualified.
