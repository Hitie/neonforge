# Standalone qualification workloads

The source build includes two repeatable qualification executables. They use original fixtures and do not read, launch or modify a game installation.

```powershell
cmake --build build --config Release --parallel 2
ctest --test-dir build -C Release --output-on-failure
build/Release/nf_model_qualification.exe 10000 1313231171
build/Release/nf_runtime_longevity.exe 10000
```

`nf_model_qualification` accepts a random-case count per input domain (1–100000) and an optional unsigned 64-bit decimal seed. The default is 512 cases and seed 1313231171. Each domain also receives the original input, every single-byte deletion, empty/wrong-root/duplicate-field inputs, size and nesting boundaries, malformed Unicode and nonfinite-number tokens. Random operations insert, replace, truncate, duplicate and delete bytes. Generated cases stay in memory.

The workloads exercise resource projects, compiler projects, compiler artifacts, source-language text, data projects, data checkpoints and console commands. Failed reloads must retain the last valid snapshot and generation. Accepted reloads must be repeatable without changing the generation again. Data checkpoints must restore into a separate session. Diagnostics remain bounded valid UTF-8. Rejected console commands must preserve the visible settings, bindings, menu and focus state. Source text mutations are wrapped in valid JSON so the compiler lexer and type checker receive their own malformed-input coverage.

`nf_runtime_longevity` accepts 1–100000 owner lifecycle rounds, defaulting to 256. One persistent runtime repeatedly creates and closes two contexts with the same names. Each round combines event subscription/emission, alternating task execution/cancellation through close, alternating typed text/data/inline-vector calls, including an embedded-NUL text payload, a service lease, worker completion/cancellation and context shutdown. It checks stale tokens, provider pinning and copied result survival. Every round must end with zero live contexts, subscriptions, tasks, services, leases, typed functions, typed results and retained payload bytes. Job queues and buffer reservations must return to zero before shutdown, and shutdown must suppress pending completions.

These are deterministic mutation and ownership tests, not exhaustive fuzzing or proof of zero process-memory growth. Accounting covers runtime-owned resources exposed by the API; allocators may retain capacity and native callbacks can allocate independently. Real access violations, hostile native plugins, hardware power loss, browser rendering and engine acceptance require separate qualification. Timing on these workloads establishes no comparison with another framework.
