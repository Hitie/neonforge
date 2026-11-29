# Offline unwind metadata

`nf_image unwind` checks declared x64 runtime-function ranges and version-1 unwind structures in a selected offline PE image. It reads bytes without loading the image, walking a stack, registering a function table, following imports or executing exception handlers.

```powershell
tools/nf_image.exe unwind runtime/NeonForge.Core.dll
tools/nf_image.exe unwind <offline-image> --rva <decimal-rva>
```

Source builds put the tool under `build/Release`. Summary output contains the observed image SHA-256, counts of declared ranges and unique unwind records, structural metadata bytes, chained/handler-bearing range counts and maximum chain depth. An optional query reports one declared range and its resolved primary metadata. All integer quantities are decimal strings. Paths, names, timestamps, image bases, account details, handler-specific payload bytes and live addresses are omitted.

Every result/error keeps `activation_authorized`, `engine_adapter_ready` and `game_tested` false. Exit status is 0 for a valid summary/query, 2 for a query not covered by a declared range, and 1 for refused, malformed or unsupported input. An absent exception directory reports `unwind_absent`. Missing metadata does not identify safe leaf functions or prove that the image has no functions; [Windows leaf-function rules](https://learn.microsoft.com/en-us/cpp/build/x64-calling-convention?view=msvc-170#unwindability) permit functions without such entries.

## Validation scope

The original [PE section/export model](image-metadata.md) validates the image before the exception directory is considered. Nonempty directory entries must be sorted, nonoverlapping, begin-inclusive/end-exclusive ranges wholly inside nonwritable, file-backed executable bytes. The directory and unwind structures must be four-byte aligned, readable, nonwritable, nonexecutable file-backed data. These conservative rules can refuse merged or unusual layouts that Windows accepts.

The v1 record shape and flag meanings follow [Microsoft's x64 exception documentation](https://learn.microsoft.com/en-us/cpp/build/exception-handling-x64?view=msvc-170). The checker validates known flags, handler/chain exclusion, frame declarations, descending prolog offsets, opcode operand-slot widths, supported register classes, allocation operands and far saved-slot alignment. Operand slots are distinguished from operation offsets. Unknown versions/opcodes and truncated structures are refused. Prolog lengths must fit each referring runtime range. Padding contents and shortest allocation encoding are not required.

Chained records are resolved iteratively with cycle and depth checks. Every embedded parent range is checked, and frame header bytes must agree across links. A parent triple need not appear separately in the top-level directory. Exact shared unwind-info RVAs are parsed once, while different overlapping structural spans and directory aliases are refused. Reusing unchained metadata does not reuse another range's primary start/end.

Limits are 131,072 top-level entries, 131,072 distinct unwind-info records, 32 MiB of counted structural metadata and 64 chain links. The existing file reader retains its 512 MiB image limit and pinned local single-link/reparse/writer checks. Physical slot counts and all references are checked before access; language-specific handler data has no known general length and is left opaque.

Handler RVAs must identify checked code bytes, but no handler is called. A range can describe only a compiler-generated portion of a function. The checker does not decode instructions, prove complete function boundaries, simulate stack/register state, validate handler-specific semantics or establish a calling convention. Declared metadata is not permission to call, hook or activate an engine adapter. The existing [symbol-contract verifier](symbol-contracts.md) remains an independent static byte/permission check.

## C++ helper

Include `neonforge/unwind.hpp` and link the matching C++20/MSVC Release `NeonForge.Image.lib`. `parse_unwind(bytes)` borrows its span only during parsing and returns an owned `UnwindTable`. `functions()` exposes immutable copied metadata; `function_at(rva)` performs a binary search over top-level ranges. Returned pointers expire when their table storage is replaced or destroyed. Concurrent const reads require an externally protected lifetime.

Each `UnwindFunction` describes its local range/info, prolog and physical slots, operation count, frame fields and chain depth. Primary range/info and effective handler flags/RVA are copied from the resolved chain; unchained shared info keeps the current referring range as primary. These RVAs are metadata integers, not callable pointers. Counts include cached structural records rather than unknown handler payload sizes. The helper uses the standard library only and is separate from runtime C ABI tables.

`examples/native/unwind_ranges.cpp` constructs an original in-memory fixture and demonstrates half-open lookup without executing its bytes. Native tests cover malformed tables, slots, flags, sharing, frame agreement, cycles, cached-parent depth limits and ownership. The CLI suite independently compares original Core records with [Windows function-table lookup](https://learn.microsoft.com/en-us/windows/win32/api/winnt/nf-winnt-rtllookupfunctionentry), without invoking Core exports or performing stack unwinding. These checks do not qualify Cyberpunk integration.
