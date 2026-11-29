# Build and verification

Lua session tests run mixed native/Lua session transitions and an independent seeded resource model. Shipped-host fixtures cover active, unpumped and failed-start scoped work; extracted packages run the original Lua session example. See [Lua session scopes](lua-sessions.md).

Standalone session tests cover controller identity, generation cleanup, pinned providers, executing callbacks and nonblocking worker cancellation. Real DLL fixtures cover partial startup and refusal to unload a held worker; extracted-SDK tests rebuild the C session example. See [sessions](sessions.md).

Target: Windows x64, C++20. The source includes both a conventional CMake build and a direct-MSVC script for the tested local environment. No game SDK headers are needed for the current standalone runtime.

## CMake

```powershell
cmake -S . -B build -A x64 -DPython3_EXECUTABLE="C:/path/to/python.exe"
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Use a Windows SDK and the MSVC C/C++ workload. Python 3.10+ is used for integration and tool tests. The tested local compiler is MSVC 19.51 for x64 with Windows SDK 10.0.26100.0. The direct script detects the newest installed MSVC under Visual Studio 2026 Community and configures those SDK headers/libraries explicitly:

```powershell
.\build.ps1 -Python "C:/path/to/python.exe"
```

If tool discovery is restricted, pass the Python executable explicitly and run MSBuild with the permissions needed to read the installed toolchain metadata. Filesystem link fixtures require ordinary Windows link permissions and are confined to temporary test directories.

## Tests and proof boundaries

Package tests cover JSON, Unicode, malformed paths/manifests, semantic versions, dependency ordering/cycles and capability checks. Kernel tests exercise the real DLL, context ownership, callback mutation, task cancellation, leases, settings persistence, exact JSON preservation, stale runtime IDs and 100 cleanup cycles. Integration tests load actual C/C++ DLLs and prove service exchange, restart persistence, all-query-before-start behavior and failed-start cleanup. ABI tests pass deliberately truncated tables to the shipped examples and generated starter. Tool tests exercise real ZIP/filesystem operations, modified-file preservation and rollback. The Windows probe resolves system-library name/ordinal exports and performs representative timer calls.

Typed tests exercise exact numeric conversions, function signatures, caller-owned result storage, callback shutdown/mutation, nesting and resource limits. The SDK includes the typed C demo and an import library; distribution tests rebuild and run that example using only the extracted SDK.

Script tests exercise per-mod isolation, quotas through protected module calls, OOM/result cleanup, exact typed integers, nested/self-removing callbacks, cancellation, 100 reload cycles and original SDK Lua demos. Mixed-entry tests check syntax preflight before native startup and attributed callback errors. Script benchmarks verify real work and cleanup without CI timing thresholds.

Data tests verify full-width integers, compound/array domains, immutable snapshots, failed/stale batches, clone independence, provenance and retained-data budgets, moved-from handles and thread/lifetime checks. CLI and extracted-SDK tests run the actual original patch project and verify deterministic plans and diagnostics.

Authoring tests exercise additive schema inheritance, typed templates, unused-definition validation, graph depth/cycle/fanout limits, checkpoint corruption rejection and exact round trips. Native sessions preserve last-valid readers; the companion developer store supplies watched reload, handle-bound publication and process-termination recovery checks. Extracted SDK workflows use their packaged native validator.

Resource tests exercise deterministic dependency/version resolution, schema-checked properties and ownership expectations, transitive/nested references, localization fallback, conditional appearance priorities, SHA-256 cache identity and immutable last-valid resource sessions. CLI and extracted-SDK tests run original multilingual/appearance projects and independently check content hashes. These remain symbolic catalogs without game assets or engine decoders.

These tests establish standalone behavior only. They do not establish engine reflection, resource loading, script compiler correctness, live reload of native modules, game performance or compatibility with other mod loaders.

## Regression coverage

Runtime and package regression tests cover API truncation, JSON numeric/size preservation, allocation-address runtime identity reuse, query/start ordering and installer schema validation. These cases were observed failing before the corresponding fixes and passing afterward.

## Published evidence

`tools/publication.py` prepares bounded evidence for upload: benchmark measurements without machine environment or recording timestamps, and a JUnit summary without hostnames, commands, traces or raw test output. The CI job uses `--allow-partial` so a failed earlier step can still publish available test outcomes. Invalid evidence returns a failure; validated files can still be uploaded, including a failing JUnit summary. Detailed logs remain available in the local build directory. Published benchmark summaries are display-only; fresh comparisons require the complete local environment record.

## Dependency requirements

The [linkage metadata helper](linkage-metadata.md) has original name/ordinal/fallback/sharing fixtures, malformed table/target cases and exact maximum-count tests. CLI results are independently compared with a Python PE reader on original SDK images. Extracted SDK checks compile its in-memory consumer against the shipped static helper. No dependency DLL is searched for or loaded and no relocation is applied by these checks.

The [unwind metadata helper](unwind-metadata.md) has native malformed/boundary/chain fixtures and an independently built CLI fixture. Original Core declared records are compared with Windows lookup results without executing exports or unwinding. The extracted SDK compiles and runs its synthetic consumer against the shipped helper library. These tests establish structural metadata behavior only.

Offline [symbol-contract tests](symbol-contracts.md) build independent synthetic PE fixtures with known file offsets and byte values. They cover all-required matching, whole-image/kind/hash/RVA mismatches, direct exports, forwarded/absent entries, code/data permissions, zero-fill and schema/input/privacy refusals. Native tests also reject empty moved-from contract storage. Extracted SDK tests exercise the shipped checker and template against the original Core DLL without invoking exports.

The [offline image helper](image-metadata.md) has native range/export mutation checks, checked-file CLI refusals and an extracted-SDK static consumer. Original Core export RVAs are compared against Windows loader results without calling the exports. The Release static library uses deterministic logical object paths; archive qualification still rejects embedded local source paths. This library is C++20/MSVC-specific and does not change the runtime C ABI.

The original implementation uses the Windows API, C/C++ standard library and Python standard library. The host also embeds pinned Lua 5.5.1, built unmodified as C++ for exception unwinding; `tools/verify_dependencies.py` checks every vendored source/header hash. See [notices](../THIRD_PARTY_NOTICES.md). Windows/MSVC system components remain external requirements. No upstream mod framework code or headers are bundled. Later parser/decoder dependencies must also have pinned provenance and retained attribution before entering the distribution.
