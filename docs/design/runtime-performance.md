# Standalone runtime performance design

Measure and improve event dispatch and task cancellation at realistic high registration counts, while preserving ABI 1 and existing lifecycle behavior.

Add a native benchmark that calls the actual runtime DLL through its C ABI. Compare an unchanged baseline DLL with the candidate using the same benchmark executable. Index events by name with immutable cached token snapshots; use links embedded in canonically owned task nodes for direct task removal without an extra queue allocation.

Windows x64/C++20; original implementation; no game installation changes; no competitor superiority claims from these measurements; no timing thresholds in correctness tests; source and GPLv3 retained.

## Validation cases

- Nested event registration/removal must preserve registration order and each emission's snapshot.
- Closing an owner during dispatch must skip its remaining callbacks without freeing an executing context.
- Cancelling or closing tasks already selected by a pump must not erase an invalid queue iterator.
- Failed registration/enqueue allocations must leave indexes, ownership tables and queues consistent.
- Benchmark counts, labels, DLL identities and timing boundaries must support the reported comparisons.
