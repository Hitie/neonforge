# Offline image metadata

`nf_image` inspects selected offline PE32+/AMD64 executable or DLL files. It converts relative virtual addresses (RVAs) into checked file spans and classifies exports without loading the input image. The original C++20 model is also available through `include/neonforge/image.hpp` and `lib/NeonForge.Image.lib`.

```powershell
tools/nf_image.exe inspect runtime/NeonForge.Core.dll
tools/nf_image.exe inspect runtime/NeonForge.Core.dll --symbol nf_get_api
tools/nf_image.exe inspect runtime/NeonForge.Core.dll --ordinal 1
tools/nf_image.exe span runtime/NeonForge.Core.dll 4096 16 --code
```

In a source build, use `build/Release/nf_image.exe`. RVA, length and ordinal arguments use unsigned canonical decimal integers, without hexadecimal prefixes or leading zeroes. Symbol queries are exact and case-sensitive. Exit status is 0 for a successful inspection/span, 2 for an absent symbol/ordinal, and 1 for invalid arguments, refused files or malformed metadata.

Reports contain the input SHA-256, byte counts, section permissions, RVAs and file offsets. Integer quantities are decimal strings. Reports omit input paths, section/export names, forwarded targets, PE timestamps, preferred image bases, account information and live addresses. Errors use fixed reason codes. Every report keeps `activation_authorized`, `engine_adapter_ready` and `game_tested` false.

Use [`verify <offline-image> <contract.json>`](symbol-contracts.md) to require an exact image hash/kind and every selected export/RVA, permission and byte hash in one bounded offline contract. Verification reports use numeric entry indexes and omit supplied names, IDs and resolved locations. A full match remains static diagnostic evidence with activation disabled.

Use [`unwind <offline-image> [--rva <decimal>]`](unwind-metadata.md) for explicit bounded v1 runtime-function/chained-unwind structure checks. This opt-in command leaves ordinary image/contract parsing independent of exception metadata. A declared range is not a verified complete function or an engine-call capability.

## Range rules

Use [`linkage <offline-image> [--rva <decimal>]`](linkage-metadata.md) for ordinary unbound import/IAT and ABS/DIR64 structure checks. Dependency loading/resolution and relocation writes remain disabled; default reports omit module and symbol names.

Files are limited to 512 MiB and 96 sections. The parser checks DOS/PE headers, the AMD64/PE32+ executable flags, optional-header/directory bounds, alignment, section-table coverage and nonoverlapping raw/virtual ranges. It reads explicit little-endian fields with checked bounds, rather than casting input bytes into native structures. It validates the section/export subset, not every PE directory or the complete Windows loader contract.

`locate(rva, length)` requires a nonempty span wholly inside the declared headers or one section. Results distinguish headers, file-backed code/data, virtual zero-fill and spans crossing from file bytes into zero-fill. Zero-fill and mixed spans have no file offset. Raw alignment padding beyond a positive `VirtualSize` is excluded from addressable evidence. A zero `VirtualSize` uses the declared raw size. `code_span` additionally requires executable, nonwritable, completely file-backed bytes. An executable/writable section can be described, but cannot satisfy that code-span requirement.

Section alignments below a page use equal file/section alignment and matching raw/virtual offsets. Empty sections, overflowing/aligned overlaps, header aliases, truncated data and cross-region strings are refused. These conservative rules can refuse unusual images that a particular loader accepts.

## Export rules

The model accepts at most 65,536 function slots and 65,536 names, with bounded printable ASCII strings of at most 512 bytes and a 4 MiB aggregate string budget. Name tables must be strictly sorted; duplicate names, invalid ordinal indexes and overlapping table structures are refused. Multiple names may refer to the same ordinal. Unnamed slots and zero-valued holes are distinct; a hole does not resolve.

A function RVA inside the export-directory range is a forwarded export. Its NUL-terminated target must remain within that range and use a module/target separator; ordinal forwarders require a bounded decimal ordinal. Forwarders remain metadata: neither the CLI nor model follows them, loads a target module, or returns a callable address. A direct export may denote code or data, including virtual zero-fill. Its presence alone does not establish a function signature or safe call.

The [Microsoft PE format](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format) defines the section sizes, sorted export-name table and forwarder range used by this model.

## File and ownership rules

The CLI opens a fixed-drive local path of at most 240 characters. It pins all ancestor directories and the selected file, refuses reparse points, device/stream/traversal paths and files with multiple hard links, and denies concurrent writers or deletion while reading. It streams the file in 64 KiB chunks and checks file identity, size, last-write time and link count again before parsing. The result describes the copied bytes at observation time; it is not an ongoing identity lease or protection against privileged/same-account tampering.

The C++ model borrows a byte span only during `parse`. Returned metadata owns its section/export vectors and strings. `named` and `ordinal` return pointers into that model; they expire when its storage is replaced or destroyed. Immutable models support concurrent const reads when their lifetime is externally protected. File reading and hashing belong to the CLI, not the static library.

Use `examples/native/image_ranges.cpp` as a synthetic in-memory consumer. Link a matching Windows x64 Release MSVC/C++20 `/MD` application against `NeonForge.Image.lib`; the library uses the C++ standard library and exceptions and is separate from the versioned runtime C ABI. Rebuild it with the consuming toolchain when binary compatibility is uncertain.

Tests use synthetic malformed/range cases, seeded byte changes and original SDK binaries. An independent comparison loads only the original Core DLL in the test process and compares export RVAs with `GetProcAddress` without invoking those exports. An original forwarder fixture is inspected without following its target. None of this qualifies engine layouts, calling conventions, lifecycle timing, engine threads or Cyberpunk behavior.
