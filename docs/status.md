# Capability and evidence status

Development SDK 0.1.29. The full project remains unfinished.

| Area | Current state |
| --- | --- |
| Native standalone host and C/C++ SDK | Implemented and tested outside the game |
| Manifests, dependency graph, capability preflight | Implemented and tested outside the game |
| Context/event/task/service ownership | Implemented and tested outside the game |
| Standalone session generations and scoped contexts | Negotiated native table, nonblocking cancellation/drain and real DLL shutdown fixtures; game-session observation remains unavailable; see [sessions](sessions.md) |
| Lua session-scoped work | Explicit scoped callbacks, tasks, exports/calls and deferred registry retirement; original mixed/native and extracted-SDK checks; see [Lua session scopes](lua-sessions.md) |
| Native worker jobs, cancellation and creating-thread completions | Implemented and tested outside the game; see [worker jobs](worker-jobs.md) |
| Typed values, function signatures and native invocation | Implemented and tested outside the game; see [typed-calls.md](typed-calls.md) |
| Native/Lua structured value transport | Capability-negotiated typed arrays, vectors and original data descriptors; see [structured values](compound-values.md) |
| Native/Lua inline math transport | Capability-negotiated float32 vectors, quaternions and byte colors; see [inline math](math-values.md) |
| Settings, structured logs and mod metrics | Implemented and tested outside the game |
| Indexed events, direct task cancellation and real-DLL benchmarks | Implemented and tested outside the game; see performance.md |
| Package receipts, preservation, named profiles and interruption recovery | Implemented and tested on offline Windows fixtures, including process-kill/recovery tests; power-loss and game deployment qualification pending; see [package profiles](package-profiles.md) |
| Settings migration and project generation | Implemented developer tools, tested outside the game |
| Settings migration interruption recovery and local release qualification | Offline implementation; see [settings migrations](settings-migrations.md) and [local releases](local-releases.md) |
| Seeded model mutation and combined owner lifecycle qualification | Standalone workloads; see [offline qualification](offline-qualification.md) |
| Native/Lua/data/resource/compiler/console starters and support summaries | Implemented offline; generated projects exercised from extracted SDK packages; see [authoring](authoring.md) and [support reports](support-reports.md) |
| Standalone phase and process-cycle profiling | Opt-in host phases and verified fresh/reused-data original SDK workloads; see [host profiling](host-profiling.md) |
| Exact-build/PE/address diagnostics | Read-only identity/metadata tooling; no validated engine call map |
| Adapter baseline refusal policy | Strict offline hash comparison with pinned inputs and bounded reports; matching hashes never authorize activation; see [adapter policy](adapter-policy.md) |
| Native offline PE range/export model | Original C++20 helper and read-only CLI; synthetic ranges and original SDK exports checked; no callable engine addresses; see [image metadata](image-metadata.md) |
| Offline symbol contracts | Exact whole-image/export/RVA/span permission and byte-hash checks; all requirements mandatory, index-only reports and activation disabled; see [symbol contracts](symbol-contracts.md) |
| Offline x64 unwind metadata | Bounded v1 table/opcode/chain structure checks, owned range lookup and original Windows lookup comparison; instruction/stack/handler semantics remain unverified; see [unwind metadata](unwind-metadata.md) |
| Offline imports and base relocations | Ordinary unbound import/IAT and ABS/DIR64 structure checks, bounded owned lookups and index-only reports; no dependency resolution or relocation writes; see [linkage metadata](linkage-metadata.md) |
| Windows WINMM export probe | System-library experiment; no game bootstrap qualification |
| Original offline bootstrap and callback-slot surrogate | Implemented and tested outside the game; see [bootstrap harness](bootstrap-harness.md) |
| Original thread-directed Windows DLL bridge | Actual cross-process fixture, identity refusals, owner-thread work, repeat sessions and cleanup; see [window bridge](window-bridge.md). Game attachment remains disabled |
| Attachment controller ownership and recovery | Offline original-process and protocol-fault checks for delayed replies, bounded same-request retries, malformed snapshots and partial release; see [window bridge](window-bridge.md) |
| Developer console, setting/input schemas and browser workbench | Implemented and tested outside the game; command queue requires native validation; see [developer console](developer-console.md) |
| Original game-loadable bootstrap | Not implemented/qualified |
| Engine lifecycle, native registration and reflection | Not implemented |
| Standalone Lua values/calls/events/tasks/settings/local modules/reload | Implemented and tested outside the game; see [scripting](scripting.md) |
| Lua game observers/lifecycle/input/overlay | Not implemented |
| Original offline typed data/transaction engine and authoring CLI | Implemented and tested outside the game; see [data model](data-model.md) |
| Actual TweakDB edits | Not implemented |
| Original offline resource catalog, typed composition, localization and appearance rules | Implemented and tested outside the game; see [resources](resources.md) |
| Archive/resource/appearance/world/quest extensions | Not implemented |
| Original offline compiler, typed IR, artifacts, persistent cache and file-based build/watch tools | Implemented and tested outside the game; see [compiler](compiler.md) |
| Game-script bytecode emission and engine integration | Not implemented |
| Game UI, input and player/world services | Not implemented |

The [foundation map](offline-coverage.md) traces every roadmap group to narrow offline scopes and source/test references. All engine integration scenarios remain unqualified.

The roadmap tracks 95 broad capability groups. These groups include extensive game behavior; the working standalone services are not counted as completed game systems. Additional developer tools implement parts of that scope and improve diagnostics, but do not establish feature parity with all six reference frameworks.

Every future capability must identify its implementation, negative/lifecycle tests, exact executable identity and observed in-game acceptance scenario. A successful build, old log, archive index or matched address is insufficient evidence of runtime behavior.

## Next integration gate

Complete the [offline readiness plan](design/offline-readiness.md) before live integration. Read-only installation research supplies build identity, format and type evidence. Offline values/transactions, templates/inheritance, checkpoint import/export and caller-driven last-valid reload are implemented. The developer store now supplies polling file watching and tested process-interruption recovery. Hardware power-loss qualification, engine object/native transport and engine adapters remain pending.

After that offline gate, qualify a complete original bootstrap, demonstrate safe initialization timing and verify the first engine lifecycle/native call on an isolated candidate profile. Only then enable the corresponding adapter capability. The SDK candidate remains intended for standalone developer evaluation.

## Benchmarking

No game FPS, frame-time, memory or compatibility superiority claim is supported yet. The native counters provide a basis for later measurements. Comparisons must use the same game build, scene, settings, mod workload and repeated runs, with overhead and failure cases reported.
