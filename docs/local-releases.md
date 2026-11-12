# Local release qualification

`tools/release_sdk.py` builds and qualifies a new standalone SDK candidate entirely on the local computer. It performs no GitHub, upload, signing, tagging or game operation. Run it from the original source checkout with Python 3.10+, CMake and an x64 Windows C/C++ toolchain:

```powershell
python tools/release_sdk.py qualify --source . --build build --output dist/local-candidate
python tools/release_sdk.py verify dist/local-candidate
```

The output directory must be absent and outside source-export directories. Existing releases are never replaced. Qualification configures/builds Release, enumerates the complete CTest graph, runs it, records native/Lua benchmark smoke workloads, and requires a matching source/build/evidence receipt. It checks package, CMake, runtime and documentation versions before publishing. Source changes during qualification abort the operation.

A successful directory contains source/SDK ZIPs, build metadata, sanitized JUnit and benchmark evidence, a release manifest and an outer SHA-256 index. Archive entries carry their own checksum indexes. Every file is bounded, checked and scanned before a verified staging directory is published without replacement. Failures can retain local staging and private command evidence under the selected build directory; incomplete directories are not published as releases.

Evidence includes only approved test names/outcomes, versions, counters and benchmark fields. Raw command output, hostnames, timestamps, paths and benchmark environment data remain private. Archive checks reject private directories, malformed names, duplicate entries, links, unexpected metadata, credentials, unapproved addresses and reserved publication labels. Binary checks scan raw bytes and actual UTF-16 text without joining separate import names. One reviewed numeric conversion table is recognized only by its exact surrounding bytes in the compiler's read-only PE data section; other address matches remain subject to the same checks. Release evidence binds complete artifact hashes.

`verify` rechecks the release/build manifests, source/SDK versions and shared content, outer and inner hashes, archive structure, successful test outcomes, benchmark/runtime identity and content policy. Recomputing a checksum index does not turn failed test evidence into an accepted release. These checks compare recorded local evidence; they do not authenticate a publisher or resist deliberate rewriting by an account that can already modify the source and receipts. The internal preparation API exists for tests and consumes a matching local verification receipt; the supported qualification command generates its own evidence.

Benchmark evidence remains standalone smoke measurement. It does not prove game FPS gains, compatibility or superiority over other frameworks. The candidate remains a development SDK until the capability ledger's engine scenarios and release gates are qualified separately. The original license and dependency notices remain inside both archives.
