# Offline import and relocation metadata

`nf_image linkage` checks ordinary unbound PE64 imports and base-relocation structures in an explicitly selected offline image. It never searches for dependencies, loads a DLL, resolves a symbol, reads a live IAT or applies a relocation.

```powershell
tools/nf_image.exe linkage runtime/NeonForge.Core.dll
tools/nf_image.exe linkage <offline-image> --rva <decimal-rva>
```

Source builds place the inspector under `build/Release`. Summary reports contain the observed file SHA-256, module/import/name/ordinal counts, relocation/block/padding counts, counted metadata bytes and IAT-directory presence. An optional RVA query describes a containing eight-byte IAT slot, a DIR64 target, or both. Numeric quantities use decimal strings; module indexes start at 1 in reports and at 0 in the C++ model.

Reports omit module/symbol names, paths, PE timestamps, image bases, stored pointer values, environment/account details and live addresses. Every result/error retains disabled activation/Game/engine flags. Successful reports also state `imports_resolved: false` and `relocations_applied: false`. Exit status is 0 for a valid summary/query, 2 for an uncovered query, and 1 for invalid, refused or unsupported input. `linkage_absent` means the inspected import, relocation and IAT directory pairs are absent; it is not a loader-readiness result.

## Supported structures

The existing [image model and checked file reader](image-metadata.md) validate the copied PE32+/AMD64 snapshot first. The directory, thunk and relocation layouts follow the [Microsoft PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format). The inspection supports ordinary unbound imports, an optional IAT envelope, ABSOLUTE padding and DIR64 targets. Bound-import directories, nonzero import binding timestamps, delay-load directories and other relocation types are explicitly refused rather than omitted.

Import descriptors must terminate inside their declared directory, with zero trailing bytes. Lookup and IAT arrays are aligned, contiguous, file-backed and terminated; their unbound values and terminators must agree. An absent original lookup table can use the IAT, and an exact explicit lookup/IAT alias is supported. Named selectors use bounded aligned hint/name records; ordinal selectors cannot carry reserved bits. The IAT envelope, when present, must cover every referenced slot and its terminator.

Module names are bounded ASCII basenames. Paths, device names, unsupported characters and case-folded duplicate module descriptors are refused. Each module's selectors must be unique; distinct modules may share an exact hint/name record. Different overlapping structural spans are refused. The C++ model owns names for authoring tools, while the packaged CLI never prints them.

Relocation blocks must be aligned, page-based and wholly inside their declared directory. ABSOLUTE entries are counted as padding without interpreting a target. DIR64 targets must supply eight declared file-backed code/data bytes; headers, raw padding, zero-fill and mixed spans cannot supply them. Duplicate/overlapping targets and a contradictory relocations-stripped flag are refused. Blocks may be out of page order and targets may be unaligned. A target can cross a page boundary if its complete declared section/file span permits it. The stored pointer value is not interpreted.

## Bounds and limits

Limits are 4,096 modules, 131,072 imports across all modules, 262,144 DIR64 records, 65,536 relocation blocks, 32 MiB of counted structural metadata and 4 MiB of string accounting. Input images retain the existing 512 MiB limit. String accounting includes parsed strings and copied symbol names; structural counts include cached hint records and referenced tables. Unused bytes in an IAT envelope are not counted as parsed table structures.

All table references and spans are checked before access, including 64-bit thunk reads and page/offset arithmetic. Shared name records are cached and owned slots/targets are sorted for binary-search lookup. Empty module descriptors, malformed terminators and conflicting metadata aliases are refused. Native tests exercise the exact count limits and refusal of the next item, not just small fixtures.

These are conservative structural rules, not the complete Windows loader contract. Bound/delay/merged/overlapping or unusual valid layouts can be refused. Imports do not prove dependency availability, API-set mapping, symbol ABI or calling conventions. Relocation records do not prove valid pointer values, rebasing correctness or complete relocation coverage. Neither command success nor an absent table authorizes module loading, game attachment, engine calls or hooking. [Symbol contracts](symbol-contracts.md) and [unwind metadata](unwind-metadata.md) remain independent opt-in evidence.

## C++ helper

Include `neonforge/linkage.hpp` and link a matching C++20/MSVC Release `NeonForge.Image.lib`. `parse_linkage(bytes)` borrows bytes only during parsing and returns an owned `LinkageTable`. `modules()`, `imports()` and `relocations()` expose immutable metadata. `import_at(rva)` and `relocation_at(rva)` cover begin-inclusive/end-exclusive eight-byte spans; an IAT terminator is not an import. Returned pointers expire when their owning storage is replaced or destroyed. Concurrent const reads require a protected lifetime.

Import records retain their original module index after sorting by IAT RVA. Names, ordinals and hints describe on-disk selectors, not resolved function pointers. The helper uses the standard library only and adds no runtime C ABI capability. `examples/native/linkage_ranges.cpp` demonstrates an original in-memory image with one import and one relocation; its bytes are never executed. The CLI tests compare original SDK counts against a separate Python PE reader without resolving dependencies or applying relocations.
