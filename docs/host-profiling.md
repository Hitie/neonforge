# Standalone host profiling

Run an original standalone package set with optional phase timings:

```powershell
runtime/neonforge.exe run examples/scripts data/profile-demo --ticks 3 --profile
```

`--profile` and `--ticks` may appear in either order. Duplicate, missing or unknown options fail before dynamic mod loading. The normal command keeps its existing JSON fields and output behavior. Profiling adds a `profile` object with format 1, the actual core runtime version, the steady-clock name, a completion flag and decimal nanosecond strings.

| Timing | Boundary |
| --- | --- |
| `discovery` | Read and validate package manifests. |
| `dependency_resolution` | Resolve the original load graph and capabilities. |
| `core_load` | Load the core DLL and negotiate its API tables. |
| `runtime_create` | Create the runtime and standalone host state. |
| `module_prepare` | Create contexts, load modules and validate their declared identities before start. |
| `module_start` | Start modules and deliver synchronous host-ready callbacks. |
| `startup_ready` | Elapsed time from entry into `wmain` through host-ready delivery. |
| `ticks` | Pump the requested task/worker-completion cycles. |
| `shutdown` | Close/release owned resources, prepare the report and destroy the runtime on a safe exit. |
| `run_total` | Elapsed time from `wmain` entry through the recorded shutdown work. |

Deferred work belongs to the tick phase. Process-loader/CRT work before `wmain`, final JSON serialization/output, DLL unload after the run returns and process termination are outside internal `run_total`. Instrumentation adds small clock/bookkeeping costs; phase sums need not equal the elapsed totals.

`complete` is true only for successful work and safe runtime shutdown. Failed starts and incomplete ownership can produce partial timings with `complete: false` and a nonzero process exit. An unsafe shutdown retains library mappings as before. Timings never authorize engine access or turn an incomplete run into accepted benchmark evidence.

## Whole-process benchmark

The SDK includes a repeatable runner for its four original native/Lua provider/consumer fixtures:

```powershell
python tools/startup_benchmark.py --sdk . --samples 7 --warmup 1 --output startup-results.json
```

It validates the recorded checksums of the known host, core, fixture sources/manifests and plugins, copies them into owned temporary storage, and launches a fresh standalone process for every operation. It verifies four started modules, callback work, zero final ownership counters, successful completed profiles, native/Lua result 42 and the exact unsigned-integer example. It rechecks input identity after measurement. The SDK and its existing settings remain unchanged; an existing output file is never replaced.

Two scenarios distinguish fresh data directories from a reused data directory. Reused data receives one untimed setup run; each scenario also discards the requested warmup runs. This does not flush operating-system caches and is not a hardware cold-cache test. Every measured operation includes process creation, discovery, load, initialization, three pump cycles, shutdown and exit. Internal `startup_ready` samples are reported separately from complete process-cycle samples.

Reports contain raw samples, minimum/median/nearest-rank p95, verified counters and artifact/fixture hashes. They omit local paths, environment, timestamps, logs and settings contents. The fixture digest binds the selected file hashes and SDK checksum metadata; hashes check recorded input identity and do not authenticate a publisher. The runner executes trusted native code from the selected SDK. Its accepted output and generated work are bounded; native code is outside a security sandbox or hard execution-budget guarantee.

These measurements cover standalone host cycles. They establish no game-startup, FPS, frame-time or external-framework performance claim. Game-loadable bootstrap and engine lifecycle acceptance remain separate work.
