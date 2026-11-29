# Offline bootstrap surrogate

`runtime/nf_bootstrap_harness.exe` loads the original `NeonForge.Bootstrap.dll` and exercises a callback slot supplied by the surrogate application. It checks startup, routes frames through the core, then restores the slot and releases the runtime. It does not install a game loader or patch machine code. Cyberpunk startup timing, engine addresses and game-hook compatibility remain unqualified.

```powershell
.\runtime\nf_bootstrap_harness.exe
.\runtime\nf_bootstrap_harness.exe --identity
.\runtime\nf_bootstrap_harness.exe --expected-sha256 EXPECTED_LOWERCASE_SHA256
```

The default demo identifies its own executable for fixture setup. `--expected-sha256` accepts an independently supplied expected hash and rejects a mismatch before creating runtime storage or changing the callback slot. The identity operation hashes the current executable file, bounded to 16 MiB; it does not authenticate loaded memory or a function signature. Normal output contains counters and restoration flags, without absolute paths or machine details. `--identity` explicitly prints the executable hash.

## Adapter API

Include `neonforge/bootstrap.h` and negotiate `nf_get_bootstrap_api(1, sizeof(nf_bootstrap_api), &api)`. Use the import library `lib/NeonForge.Bootstrap.lib`, or resolve the export from an explicitly loaded DLL as the example does. The matching core DLL must be available alongside it. Original source is `examples/native/bootstrap_harness.cpp` with `bootstrap_host.hpp`; it builds as a Windows x64 C++20 application.

The host supplies a format-1 table with readiness, route-read and route-compare-exchange callbacks. A route consists of a function and userdata pair. Compare-exchange must update both together or leave them unchanged. All host operations and route delivery use the creating thread. Hosts must stop retaining removed callback snapshots. The adapter cannot make an arbitrary concurrent hook obey that contract.

`create` copies the data-root and expected-hash options and returns a detached instance. Host callback code and userdata remain borrowed until `release`. At most 64 instances may be retained by a loaded module. API tables and handles belong to that module instance and must be discarded when it unloads.

`start` verifies readiness, executable identity and the original route before creating a runtime/context and installing the adapter. `info` exposes state, admitted-frame/error counts and borrowed runtime/context handles. Do not close or destroy those borrowed handles directly. If a client creates additional contexts, it owns their shutdown. Independent instances should use appropriate data roots for their own settings.

## Frames and removal

An attached frame forwards the original callback, rechecks host readiness, emits `nf.bootstrap.frame`, pumps deferred tasks and delivers ready worker completions. The event payload is `nf_bootstrap_frame` with its size, reserved field and frame value. It is borrowed during event delivery. Readiness loss suppresses runtime dispatch until readiness returns. Reentrant frames return `NF_E_STATE`; foreign-thread delivery returns `NF_E_THREAD`. Stop/release during a frame returns `NF_E_BUSY`.

`stop` restores the exact original route and closes/releases the owned core state. A foreign replacement is left untouched and blocks removal. Failed installation attempts roll back when ownership can be established; ambiguous state remains `NF_BOOTSTRAP_BLOCKED`. In that state, `route_installed` records retained responsibility and may be true even when the slot cannot be proven to contain the adapter. Repair the host-side route to the adapter or exact original route, then retry stop.

After route restoration, an extra caller-owned context or lease can still block core destruction. The instance remains loaded and reports the live runtime for cleanup; close/release that extra ownership and retry stop. `release` succeeds only in detached state with no retained runtime/route. `last_error` provides a bounded static explanation using the usual capacity/needed buffer convention.

Stop and release every instance before unloading the DLL or destroying callback userdata. Perform these operations outside `DllMain`; context shutdown may wait for cooperative workers. The DLL performs no automatic runtime initialization, route installation or blocking shutdown in `DllMain`. A non-cooperative worker can delay cleanup. This harness establishes behavior under its declared host contract, not live-game readiness.

See the [bootstrap contract](design/bootstrap-harness.md) and [capability status](status.md).
