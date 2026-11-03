# Offline compiler

`nf_compiler` checks original `.nfs` source and emits typed structural IR. It runs outside the game. It does not produce game bytecode, execute programs or change any game file.

```powershell
.\runtime\nf_compiler.exe check examples\compiler\original-project.json
.\runtime\nf_compiler.exe compile examples\compiler\original-project.json
```

Pass `-` instead of a path to read the project from standard input. Results go to standard output. Failures go to standard error as JSON with a `code`, `message` and, when known, a `span`.

| Exit code | Meaning |
| --- | --- |
| 0 | The project is valid |
| 1 | The project was rejected |
| 2 | The command was used incorrectly |
| 3 | A system error occurred, such as an unreadable file |

## Project format

A project is JSON with `format` set to `1` and a `files` array. Each file has a safe lowercase relative `path` ending in `.nfs` and its UTF-8 `source`. Imports only resolve within the project, and nothing is read from disk. File order does not change the result.

## Language

Language version `neonforge-script-1` has `i64`, `bool` and `string` values, and `void` function returns.

```text
module demo.main;
import demo.math as math;

const start:i64 = 21;

fn answer()->i64 {
    return math.twice(start);
}
```

It supports module constants, typed functions, immutable `let`, `if`/`else`, `return`, calls, and arithmetic, comparison and logical operators. There are no implicit conversions, overloads, classes, assignments, loops or native bindings. Imports are direct and are not re-exported. Local names cannot shadow visible names. Unreachable statements and missing returns are rejected, and every function is checked, even if unused.

## Output

The plan lists source hashes, modules, typed function bodies and a source map. Function declarations, parameters, constant literals, statements and expressions carry stable IDs with source locations. Offsets are zero-based UTF-8 byte positions with exclusive ends; lines and byte columns start at one. `cache_key` changes with any source change, including comments and spacing. `engine_adapter_ready` and `game_tested` remain `false`.

## Limits

| Item | Limit |
| --- | --- |
| Project input and total source | 1 MiB |
| Files | 64 |
| Tokens per project | 131072 |
| Functions per project | 1024 |
| Parameters per function | 64 |
| Bindings per function | 1024 |
| Parser nesting | 128 |
| Emitted nodes | 65536 |
| Expanded IR bytes / JSON values / depth | 16 MiB / 262144 / 64 |
| Decoded string bytes | 16384 |
| Identifier bytes | 128 |
| Virtual path bytes | 240 |

`CompilerSession` keeps the last valid plan when a reload fails, and must be used from the thread that created it.

## Saved artifacts and cache

`pack` reads a project and prints a versioned artifact containing its original JSON text, typed IR and integrity hashes. `verify` checks an artifact and prints a small receipt; `unpack` prints its checked IR. All three accept `-` for standard input. Native commands only read files; use the cache tool to save files atomically.

```powershell
python tools/compiler_cache.py build examples/compiler/original-project.json compiler-cache --output example.nfc
.\runtime\nf_compiler.exe verify example.nfc
.\runtime\nf_compiler.exe unpack example.nfc
```

In a source checkout, add `--compiler build/Release/nf_compiler.exe` if needed. A second identical cache build validates and reuses its entry. Source bytes and compiler bytes both participate in the cache key. Whitespace or object field order in the project JSON changes that key; the underlying IR key stays the same when the source strings are unchanged. Changes inside a source string, including comments, change both identities.

Damaged entries are rebuilt. Unsafe paths and unreadable or oversized entries fail. The cache directory's parent must exist on a local fixed drive; linked paths and overlapping operations are refused. An existing explicit output must validate with the current compiler before replacement. Invalid input preserves the previous output. Interrupted staging files are ignored, and the next invocation recovers without manual cache repair. Old entries are retained; no automatic pruning is performed.

Source-level C++ APIs are declared in `src/compiler.hpp`: `make_artifact(project_json)`, `load_artifact(artifact_json)` and `CompilerSession::reload_artifact(artifact_json)`. Artifact loading rechecks typed structures, source maps and hashes while skipping the source lexer/parser. `CompilerSession` publishes the checked IR only after the entire load succeeds. Equal IR identities retain the snapshot and generation, even if only project JSON formatting changed.

Artifacts are unsigned developer files. Integrity hashes detect damage and do not authenticate a creator. Artifact input is limited to 20 MiB, 270336 JSON values and depth 64 including the wrapper. See the [artifact contract](design/compiler-artifacts.md). These checks do not establish game execution, power-loss durability or a compiler speed advantage.

## File-based projects

Use a workspace manifest to edit ordinary source files instead of JSON source strings:

```json
{"format":1,"files":["src/main.nfs","src/math.nfs"]}
```

Paths are relative to this manifest. They must be lowercase, safe relative `.nfs` paths without duplicates. The manifest accepts only `format` and `files`. It is limited to 64 KiB and 64 files; total source and the generated project must each fit the existing 1 MiB limit. Sources must be UTF-8. File order does not change the compiled project identity. Reads reject links, hard links, path traversal and alternate streams.

```powershell
python tools/compiler_workspace.py build examples/compiler/files/workspace.json compiler-cache --output file-example.nfc
python tools/compiler_workspace.py watch examples/compiler/files/workspace.json compiler-cache --output file-example.nfc
```

The packaged tool automatically finds the packaged compiler. In a source checkout it uses `build/Release/nf_compiler.exe`, or pass `--compiler` explicitly. The cache parent and output parent directories must already exist. Sources and the manifest remain read-only, and every input is checked again before artifact publication. Output cannot replace an input.

Watch mode polls every 250 ms and waits for 500 ms of settled content by default. Set `--poll-ms` and `--settle-ms` between 10 and 60000. `--iterations N` bounds the number of polls; zero watches until Ctrl+C. Unchanged content produces no repeated build events. Missing files, invalid source and failed builds preserve the last valid output. Operational failures retry after at least one second; source changes begin a new settle interval.

Each event is one JSON line. Successful builds include `status`, `cache_hit`, cache/IR hashes and offline readiness flags. Errors contain `status:"error"` and `diagnostic` with `code`, `message` and optional `span`. Native source diagnostics retain virtual file paths and one-based UTF-8 byte line/column positions; they do not use UTF-16 editor offsets. A later successful event clears the preceding error. Standalone `build` failures go to standard error and exit nonzero; watch diagnostics are events on standard output and do not end the observer.

Watching observes source changes, not external edits to the output artifact. A damaged or unrelated explicit output is refused rather than silently overwritten. This tool supplies editor-task commands; it is not a language server or an in-game hot-reload system. See the [workspace contract](design/compiler-workspaces.md).
