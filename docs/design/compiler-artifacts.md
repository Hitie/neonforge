# Compiler artifacts and local cache

Compiler artifacts preserve an original format-1 project as UTF-8 JSON text and its typed IR. They are standalone developer files; loading one does not execute code or access game files.

## Artifact contract

Format 1 contains `format`, `kind` (`neonforge-compiler-artifact`), `compiler_version`, `source_json`, `input_sha256`, `ir` and `sha256`. The final digest covers canonical JSON for every other field. The input digest covers the exact UTF-8 project bytes. Unknown fields and incompatible compiler versions are rejected. Artifact input is limited to 20 MiB, 270336 JSON values and JSON depth 64 including the wrapper; embedded projects keep the existing 1 MiB limit. IR keeps its other existing limits.

Loading reconstructs source-level structures from the IR and checks them with the same module resolver, type checker and lowering rules as compilation. The reconstructed result must equal the stored IR, including node IDs, source hashes, locations and cache identity. Source-map ranges must be within the corresponding UTF-8 source. Loading skips source lexing and parsing, but still performs validation. Hashes detect corruption; artifacts are unsigned and do not authenticate an author or prove that supplied source produced a deliberately forged, rehashed artifact. Cache directories should be owned by the developer.

The native commands `pack`, `verify` and `unpack` use standard input/output like `compile` and `check`. Source-level APIs expose artifact creation, loading and last-valid session reload. A rejected artifact cannot change an existing session's snapshot or generation.

## Persistent cache

The Windows Python tool `compiler_cache.py build PROJECT CACHE [--output ARTIFACT] [--compiler EXE]` uses a key derived from the exact input SHA-256 and compiler executable SHA-256. A hit requires successful native artifact validation and a matching input digest. A malformed or mismatched entry is rebuilt; invalid source cannot replace the previous output. A new process can reuse an existing entry without running the compiler's `pack` operation.

Only the named entry and an optional explicit artifact output are published. Checked Windows handles reject links, alternate streams and ambiguous paths. A directory lock rejects overlapping cache operations. Flushed staging files are renamed atomically; interrupted staging files are ignored. Project and compiler inputs cannot be overwritten, and output files inside the cache are refused. Replacing an existing explicit output requires it to be a valid compiler artifact. Process interruption tests establish recovery behavior, not hardware power-loss durability.

## Validation cases

Round trips cover the original multi-module project, constants, parameters, control flow, short-circuit expressions and exact integers. Rejection cases include changed versions, unknown fields, invalid hashes, typed-IR edits with recomputed hashes, invalid source spans, malformed JSON and oversized input. Cache cases cover process restart, source and binary identity changes, corruption repair, failed compilation, atomic-write faults, process interruption, locks and linked paths. Extracted SDK checks use only packaged tools and examples.
