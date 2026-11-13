# Changes

## 0.1.29 development SDK

- Add explicit Lua session scopes for events, deferred tasks and typed functions/calls.
- Retire expired Lua registrations while keeping executing callbacks and returned value storage alive through native copying.
- Preserve ordinary Lua state and optional embedding support; close both ownership scopes on fault, reload and unload.
- Cache unchanged Lua reconciliation and maintain native scoped-context counts without scanning.
- Ship an original Lua session package and mixed-language lifecycle checks.

## 0.1.28 development SDK

- Add a separately negotiated native session API with controller-owned generations and scoped contexts.
- Cancel scoped work without waiting for running workers; retain busy callbacks and provider leases until cleanup can finish.
- Drain standalone sessions before plugin stop and retain native modules when shutdown cannot prove safety.
- Prevent Core handle allocation from wrapping and ship an original C session example.

## 0.1.27 development SDK

- Add bounded ordinary import/IAT and ABS/DIR64 relocation inspection.
- Check terminated tables, reserved bits, shared names, aliases, exact count limits and overlapping targets.
- Refuse bound/delay imports and unsupported relocation types explicitly.
- Ship owned lookup helpers and an original synthetic consumer, with no dependency loading or relocation writes.

## 0.1.26 development SDK

- Add bounded x64 v1 runtime-function and chained-unwind metadata inspection.
- Check declared code ranges, opcode slots, frame fields, shared records, cycles and chain depth.
- Add a native range-lookup helper and offline inspector query without stack unwinding or handler execution.
- Ship an original synthetic consumer and document unsupported formats and semantic limits.

## 0.1.25 development SDK

- Add strict offline symbol contracts with exact image identity, direct selectors and checked span hashes.
- Require explicit code/data permissions and all declared entries; refuse forwarders, ambiguous selectors and readiness claims.
- Keep verification reports free of supplied names, IDs and resolved locations, with activation disabled.
- Ship a descriptor schema, placeholder template and native inspector command.

## 0.1.24 development SDK

- Add an original C++20 PE32+/AMD64 metadata library with checked code/data/zero-fill spans.
- Validate export names, ordinal holes, aliases and bounded forwarders without resolving live addresses.
- Add a read-only native inspector with pinned local files and path-free reports.
- Ship the static helper library, synthetic consumer and offline image guide.

## 0.1.23 development SDK

- Add strict read-only comparison of identity baselines against selected offline executable/metadata files.
- Reject duplicate/unknown fields, malformed bounds and self-declared readiness before inspecting input images.
- Keep activation disabled and list unverified runtime requirements even when hashes match.
- Ship the baseline schema and bounded path-free diagnostic reports.

## 0.1.22 development SDK

- Bind fixture controllers to pinned process/thread creation identities and host/Core file hashes.
- Recheck account, session, integrity and window ownership before work; refuse stale or changed targets.
- Preserve cleanup access to the original thread when a new work request fails preflight.
- Keep private identity details out of default descriptor displays and smoke reports.

## 0.1.21 development SDK

- Add an attachment controller that retains ownership across timeouts, malformed replies and incomplete cleanup.
- Bound wake retries to the same pending request and reject overlapping commands.
- Verify zero Core resources and a window-thread barrier before releasing control handles.
- Exercise the controller through the shipped original-process smoke runner and repeated same-host cycles.

## 0.1.20 development SDK

- Add an original thread-directed Windows DLL bridge and a smoke runner restricted to its own hidden-window fixture.
- Verify streamed image/Core hashes, window/thread/controller identity, stale requests and bounded control records.
- Exercise repeated attachment, failed-start rollback, retained cleanup responsibility and controller-loss cleanup.
- Keep game attachment and engine capabilities unavailable.

## 0.1.19 development SDK

- Add opt-in standalone host phase timings while preserving default output and unsafe-unload behavior.
- Add fresh-process benchmarks with fresh/reused data, original native/Lua result checks and bound input identity.
- Ship the benchmark runner and preserve existing SDK settings/output files.

## 0.1.18 development SDK

- Trace all capability groups to narrow offline foundation scopes, implementation/test references and separate integration scenarios.
- Add a bounded source consistency checker that rejects incomplete maps, private references, changed scenarios and unsupported engine claims.

## 0.1.17 development SDK

- Add capability-negotiated inline float32 vectors, quaternions and byte colors without changing typed ABI layouts.
- Add immutable Lua math constructors, component access, equality and exact integer-to-float32 conversion.
- Ship an original C11 vector-call example and measure inline/structured Lua call workloads with reversible case order.

## 0.1.16 development SDK

- Add capability-negotiated native/Lua transport for original typed data values, including vectors, enums and nested arrays.
- Add immutable Lua data values, descriptor table/JSON construction and independent table export.
- Preserve typed API layouts and primitive behavior; validate descriptor domains, ownership, result budgets and allocation failures.
- Ship an original C11 structured-value example and exercise it from extracted SDK packages.

## 0.1.15 development SDK

- Add seeded model/source/artifact/checkpoint mutation workloads and persistent runtime ownership churn.
- Check last-valid reloads, repeatable generations, stale tokens, service pinning and resource cleanup across combined native subsystems.
- Restartable per-file settings migrations with shared locking, Unicode filename handling and preserved unknown values.
- Local release qualification with matching source/build evidence, sanitized test/benchmark reports and checked directory publication.
- Bounded archive integrity and content gates; release verification performs no upload or game operation.

## 0.1.14 development SDK

- Original starters for native, Lua, data, resource, compiler and console projects with checked directory publication.
- Explicit support reports containing known SDK artifact checksums and selected standalone counters without paths, logs or environment details.
- SDK build metadata, extracted-project acceptance checks and authoring/adaptation guides.

## 0.1.13 development SDK

- Named offline package profiles with explicit selection and receipt-owned updates/uninstall.
- Process-held manager locking and persistent before/after images for restartable interruption recovery.
- Checked handle-based publication, conflict preservation and process-kill coverage for package and profile operations.

## 0.1.12 development SDK

- Original native developer console with typed settings, atomic snapshot restore and bounded JSON-line commands.
- Scoped physical-key bindings, conflict checks and a rebindable Backslash menu action.
- Self-contained browser workbench with settings controls, rebinding and downloadable commands for native validation.

## 0.1.11 development SDK

- Original offline bootstrap API and surrogate application with executable identity and host-readiness gates.
- Creating-thread frame routing, callback-slot ownership, rollback and retryable cleanup states.
- Native lifecycle, worker-shutdown and extracted SDK surrogate checks; game bootstrap qualification remains pending.

## 0.1.10 development SDK

- Negotiated native jobs API with copied input, bounded results, worker execution and creating-thread completion.
- Context-owned cancellation, shutdown waits, completion exception handling and job accounting.
- Host cleanup retains libraries when ownership is incomplete; DLL detach does not join unfinished workers.
- Original C worker example and standalone lifetime/unload checks.

## 0.1.9 development package revision 3

- File-based compiler workspaces with original `.nfs` examples and deterministic cache reuse.
- Settled source watching, structured file/line diagnostics and last-valid artifact preservation.
- Input-change checks, retry handling and extracted SDK authoring checks.

## 0.1.9 development package revision 2

- Validated compiler artifacts with native pack, verify and unpack commands.
- Persistent compiler cache keyed by source and executable identity, with atomic output replacement and last-valid reloads.
- Artifact and cache recovery checks, including process interruption and packaged SDK round trips.

## 0.1.9 development SDK

- Original offline compiler with module resolution, typed checks, structural IR, source maps and deterministic cache identity.
- Native compiler commands, original examples and last-valid compiler sessions.
- Stricter Windows package paths, simultaneous settings renames and clearer malformed-package diagnostics.

## 0.1.8 development package revision 2

- Design notes now describe component contracts and validation cases.
- Published benchmark snapshots omit machine environment details and recording times.
- Test artifacts retain result summaries while omitting host details, commands and raw diagnostic output.
- Added the SkillTotal badge. Runtime interfaces and game-integration status are unchanged.

## 0.1.8 development SDK

- Original native resource catalog with stable package/version dependencies, schema-checked property composition and explicit prior-owner conflicts.
- Canonical virtual paths, nested resource/localization references, original-key provider checks and transitive dependency enforcement.
- Localization fallback and chronological ownership, typed conditional appearances and exact signed priorities with deterministic tie rejection.
- Content-based SHA-256 identity, immutable last-valid resource sessions and a packaged native CLI/original example.
- Primitive C ABI headers and GPLv3 preserved. Asset mounting/decoding and game integration remain unqualified.

## 0.1.7 development SDK

- Owned Windows checkpoint store with hash-bound current/previous commit markers, two slots, exclusive OS handle locks and stale-generation rejection.
- Flushed publication and real process-termination tests retain committed old/new snapshots without promoting prepared slots.
- Content-settled polling reload, quiet repeated validation errors, retained-state I/O retries and competing-writer conflicts.
- Checked local file handles, link/stream refusal, native bounded stdin/canonicalization and extracted-SDK workflows.
- Native and typed ABI headers and GPLv3 preserved. Hardware power-loss behavior and game integration remain unqualified.

## 0.1.6 development SDK

- Additive single-parent schema inheritance and reusable typed templates with explicit instance overrides, deterministic expansion and cycle/depth/size limits.
- Validated offline checkpoint export/import preserves schemas, values, revisions and provenance; invalid restoration cannot alter the live database.
- Caller-driven last-valid project reload retains snapshots on errors, ignores equivalent candidates and tracks schema-only changes through session generations.
- SDK checkpoint/restore/reload commands, original reusable-item example and extracted-package round-trip tests.
- Primitive ABI headers and GPLv3 preserved. File watching, durable file replacement/crash recovery, expanded transport and game integration remain pending.
## 0.1.5 development SDK

- Original native offline data engine with exact 64-bit integers, symbolic types, vectors, quaternions, colors and homogeneous arrays.
- Schema-checked create/clone/set/delete and array edits, immutable snapshots, atomic commits, stale-revision rejection and failure rollback.
- Bounded provenance and retained data, safe moved-from handles and creating-thread/lifetime checks.
- Declarative validate/plan/apply CLI, deterministic cross-owner overwrite reports and original extracted-SDK data example.
- Existing native and typed ABI headers unchanged. Expanded native/Lua transport, database templates/inheritance/reload and actual TweakDB integration remain pending.

## 0.1.4 development SDK

- Read-only full-file SHA-256 audit with visible traversal/read/change errors and known loader markers.
- Outside-game atomic report output preserves game files even when an existing report path is hard-linked to them.
- Audit tool included in SDK exports, with original filesystem and extracted-package regression tests.
- Explicit offline-readiness gate before live integration; fresh-install identity rechecked against the existing 2.5 baseline.
- Native and typed ABI headers unchanged. Expanded database types and engine integration remain pending.

## 0.1.3 development SDK

- Embedded, pinned Lua 5.5.1 with per-mod states, VM/memory limits and local text modules.
- Original typed-call/export bindings, exact uint64 values, owned events/tasks, JSON settings and logs.
- Unified native/Lua manifest ordering and syntax/query preflight before startup; attributed failures and safe teardown.
- Stop-and-reload embedding API with 100-cycle cleanup coverage, original SDK Lua demos and workload benchmarks.
- Lua MIT notices and complete pinned source included. Existing native and typed ABIs are unchanged. Game integration remains unavailable.

## 0.1.2 development SDK

- Separately negotiated typed C API with exact 64-bit integers, finite floats, UTF-8 and byte spans.
- Lossless explicit numeric conversion, copied function signatures and checked native invocation.
- Caller-owned results, bounded payload/handle counts, callback lifetime protection and close cleanup.
- C example, SDK import library and extracted-package rebuild tests.
- Base ABI 1 is unchanged. Engine reflection and Lua remain unavailable.

## 0.1.1 development SDK

- Per-topic event routing with cached immutable snapshots; unrelated topics are not scanned on each emission.
- Direct task queue removal and reusable pump scratch storage, preserving FIFO, cancellation and owner cleanup.
- Real-DLL benchmarks with verified workload counts, raw samples, artifact identities and same-workload comparisons.
- Additional nested-dispatch, selected-task cancellation, owner cleanup, queue churn and extracted-benchmark coverage.
- ABI 1 is unchanged. Game integration remains unfinished.

## 0.1.0 development SDK

- Original native runtime, C ABI, plugin host and C/C++ examples.
- Deterministic package validation, dependency graph and capability preflight.
- Owned events/tasks/services, shutdown states and non-reusable runtime/context identities.
- Exact JSON settings persistence, bounded logs and per-mod metrics.
- Native project generator, package receipts, dry runs, modified-file preservation and exception rollback.
- Settings migration, PE/address identity doctor and Windows-library probe.
- Regression coverage for ABI validation, exact settings preservation, runtime identities, startup ordering and package schema checks.

Game bootstrap and engine services remain unavailable. This is a development foundation, not a six-framework replacement release.
