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
