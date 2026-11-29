# Local support reports

`tools/support_report.py` produces a deterministic JSON summary from an extracted SDK. Windows and Python 3.10+ are required. It writes to stdout and never uploads the result or executes a binary.

```powershell
python tools/support_report.py .
python tools/support_report.py . --runtime-report runtime-report.json
```

The second form accepts an explicitly saved JSON stdout report from the standalone native host. It copies only the validated runtime version, bounded counters, discovered count and a boolean failure indicator. Free-text errors, load-order IDs and unknown fields are omitted. It does not discover a host report automatically.

The default report contains the SDK version/ABI, offline qualification flags and SHA-256 comparisons for seven known SDK artifacts: host, core, bootstrap, console, compiler, data and resource tools. It reads only fixed SDK metadata/checksum files and those known binaries. Logs, settings, saves, Git history, usernames, computer names, environment variables, addresses, timestamps and filesystem paths are not collected. Module IDs in supplied runtime reports are reduced to a count.

Artifact states are `match`, `modified`, `missing` or `unrecorded`. Overall status is `mismatch` if a known artifact is modified, `incomplete` if any is absent/unrecorded, otherwise `match`. The scope is explicitly `known-sdk-artifacts`; this is not a complete installation inventory. `SDK-INFO.json` must pass its recorded checksum and strict metadata schema before a version is reported. Local checksum comparisons do not authenticate a publisher or detect coordinated changes to binaries and their recorded hashes.

Runtime counters are emitted as decimal strings. A valid older host version is retained with `matches_sdk_version: false`. A nonempty original failure string becomes only `failed: true`; its contents are never copied. These summaries cannot establish live-game functionality or performance. The supplied SDK metadata and supported runtime mode both identify standalone operation.

Metadata is bounded: 4 KiB SDK information, 1 MiB checksum index, at most 4,096 checksum entries, 64 MiB per known binary, and 1 MiB optional runtime input. Invalid JSON, duplicate keys, nonfinite values, unsupported versions/types, links/hardlinks and inaccessible inputs fail with a fixed diagnostic and no partial report. Unknown runtime fields are ignored. The schema selects approved fields; it does not attempt to search arbitrary free text for secrets because that text is never forwarded.

Review any report before deliberately sharing it. Its hashes and version numbers are intentional build evidence. No claim of metadata-free output or game compatibility is made. The more detailed game-inventory/doctor tools have different scope and can contain paths; they are not invoked by this report generator.
