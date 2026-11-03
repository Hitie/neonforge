# Reusable data authoring and last-valid state design

Complete the next offline database milestone with schema inheritance, templates, validated checkpoints and last-valid reload.

Native C++20 using the existing model and exact JSON parser. Resolve single-parent schema/template graphs deterministically with explicit cycle/depth/expansion limits. Stage complete projects/checkpoints in a fresh database before session publication. Immutable snapshots survive successful replacement. No new dependency.

Reusing engine formats conflicts with the offline gate; a separate scripting implementation duplicates validation. Extend the original native model. Schema inheritance is additive: inherited field shadowing is rejected to preserve base contracts. Templates merge whole tagged values with explicit child/instance overrides; arrays are replaced, never implicitly concatenated. A template cannot change its inherited record type. Validate unused definitions too. Checkpoints preserve normalized schemas, exact values, revisions, commit metadata and field history; they are validated data, not authenticated provenance or game saves. Checkpoint export stays on stdout. File-backed storage and watching are described in [durable data](durable-data.md). Reload uses an independent generation counter; failed candidates retain the previous database, while equivalent candidates do not bump generation.

## Limits

- Existing format-1 projects without templates remain valid; default limits and primitive transport ABI remain unchanged.
- Inheritance depth at most 32; schemas/templates at most 4096 each, expanded fields at most 16384 per registry and encoded registry at most 4 MiB. Existing per-schema and value limits apply.
- Checkpoint JSON input/output at most 32 MiB and 262144 value/container nodes, enforced symmetrically; project CLI input remains 1 MiB. All integer counters are canonical decimal strings. Unknown fields and unsupported versions fail.
- Native session operations require the creating thread; invalid source text and wrong JSON kinds produce bounded useful errors. No apparent successful stdout on a failed CLI operation.

## Validation cases

1. Shared ancestors and unused cycles cannot evade depth/expanded-size limits.
2. Inherited required/type contracts and template overrides use exactly the production value validator.
3. Malformed or forged checkpoint structure cannot publish partial state or reset a live database through an invalid restore.
4. Session failures and equivalent reloads preserve old snapshots and generation, including parse failures and schema-only changes.
5. Round trips preserve full-width counters and chronological attribution without claiming authenticity, engine readiness or crash recovery.
