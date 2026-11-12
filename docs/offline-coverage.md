# Capability foundation map

The [capability ledger](roadmap.md) defines 95 broad target groups. The machine-readable [foundation map](../schemas/offline-coverage.json) records each group's narrow standalone scope, implementation/documentation references, source test names and unchanged integration acceptance scenario. All engine scenarios remain unqualified.

Run the consistency checker from a complete original source checkout:

```powershell
python tools/capability_coverage.py --source .
```

The tool reads source metadata only. It performs no build, test execution, game access or upload. It rejects missing/duplicate/unknown IDs, changed titles or integration scenarios, unknown test names, private/missing references, duplicate references and malformed or oversized input. References must belong to the explicit source export. A consistency failure produces no partial report.

| Foundation state | Meaning |
| --- | --- |
| `covered` | The stated narrow standalone foundation has implementation and test references. |
| `partial` | Some foundation exists; the scope names remaining work. |
| `research` | Read-only diagnostic evidence exists, without a qualified implementation. |
| `pending` | No original offline implementation is qualified for that group. |

These states describe the `offline.scope` text, not completion of the full capability group. The current map contains 21 covered foundations, 42 partial foundations, two research entries and 30 pending entries. A referenced file or test name is not proof that a test passed or that a feature behaves correctly. Test-name checks read the source CMake declarations, including conditional tests; they do not assert that every test is configured in a particular build.

The JSON report keeps foundation counts separate from `engine_qualified: 0` and `integration_ready: false`. This map format cannot mark an engine scenario qualified. Live acceptance needs separate exact-build evidence and a later evidence format. The consistency check adds traceability to release qualification; it never replaces functional, lifetime, interruption or in-game tests.

The map digest hashes compact UTF-8 JSON with sorted keys; the roadmap digest hashes its original bytes. Reports contain relative metadata, hashes and declared scopes, without local source paths, environment, timestamps, settings or logs. Each source metadata input is limited to 1 MiB and CLI output to 2 MiB. This is a source-checkout tool; the SDK carries the map for reference, while the source archive contains the complete checker and referenced implementation/tests.
