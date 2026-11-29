# Offline symbol contracts

An offline symbol contract states which exact bytes and section permissions an image is expected to contain. `nf_image verify` checks the whole-image identity, direct export or explicit RVA, declared span and byte hash against one copied file snapshot. It never loads the image, follows a forwarder, scans for fallback addresses or calls a resolved symbol.

```powershell
tools/nf_image.exe verify <offline-image> <contract.json>
```

Source builds place `nf_image.exe` under `build/Release`. No Python runtime is needed for this command. The [schema](../schemas/image-contract.schema.json) describes format 1. The packaged `examples/native/image-contract.json` is a template: its zero hashes and example RVA are placeholders, so it does not match the shipped Core DLL. Replace them with independently checked values for the selected offline build.

## Requirements

The root object has exactly `format`, `scope`, `image_kind`, `image_sha256`, `symbols`, `activation_authorized`, `engine_adapter_ready` and `game_tested`. `format` uses the canonical JSON number token `1`; `scope` is `offline-symbol-contract`; `image_kind` is `exe` or `dll`. Both hashes use 64 lowercase hexadecimal characters. All three readiness flags must be Boolean false. Unknown or duplicate keys are invalid.

`symbols` contains 1–256 required entries. Each has exactly these fields:

| Field | Meaning |
| --- | --- |
| `id` | Unique lowercase ASCII identifier, 1–96 characters; starts with a letter, followed by letters, digits, dots, underscores or hyphens |
| `lookup` | Exactly one of `{"name":"exact_export"}`, `{"ordinal":"1"}` or `{"rva":"4096"}` |
| `expected_rva` | Nonzero uint32 RVA, as a canonical decimal string |
| `length` | 1–65,536 selected bytes, as a canonical decimal string |
| `sha256` | SHA-256 of the complete selected file span |
| `region` | `code`, `read_only_data` or `writable_data` |

Export names are case-sensitive printable ASCII, 1–512 characters. Ordinals use unsigned uint32 decimal strings. Numeric strings have no signs, leading zeroes or hexadecimal prefixes; raw-RVA lookups must equal `expected_rva`. Identical selectors are invalid even under different IDs. Distinct name/ordinal/RVA selectors may deliberately describe the same underlying bytes. Entries cannot be optional, and no mask or wildcard is accepted.

The descriptor is at most 64 KiB of UTF-8 with at most 4,096 parsed JSON nodes. Invalid UTF-8, BOMs, excessive nesting, nonfinite numbers, wrong types, duplicate IDs/selectors and unsupported readiness claims are refused. Native validation enforces numeric and cross-field rules beyond the schema's shape constraints. The complete descriptor is validated before opening the selected image.

## Matching

The exact whole-image SHA-256 must match before PE parsing or any requirement evaluation. A different hash or executable/DLL kind leaves every entry `not_evaluated`. A matching hash with malformed PE metadata is invalid. SHA-256 here provides integrity comparison, not authenticated provenance or a trusted publisher signature.

Named and ordinal exports must exist, be direct and have the declared RVA. A forwarded export is refused without looking up or loading its target. Every span must fit one declared, completely file-backed region. Headers, zero-fill, mixed spans, raw alignment padding, overflowing ranges and section crossings cannot satisfy code/data requirements.

`code` requires executable, nonwritable file-backed bytes. `read_only_data` requires readable, nonexecutable, nonwritable file bytes; `writable_data` requires readable, nonexecutable, writable file bytes. The complete selected span must have the declared byte hash. Every requirement is evaluated after identity/kind checks, and all must match for success. Selecting a few bytes does not prove the boundaries or semantics of an entire function.

The existing [checked file reader and PE model](image-metadata.md) supply pinned local ancestor/file handles, single-link and reparse refusal, bounded reads and pre/post file identity checks. The descriptor's file-size bound is checked before allocating its payload. Copied bytes and the canonical contract fingerprint bind the observation; file handles are released after each read. This is not a continuing lease on either path or protection against privileged/same-account tampering.

## Reports and exit status

Reports include the observed image SHA-256, a canonical descriptor SHA-256, identity result, matched/required counts and an index-only result for every entry. Object-member order, whitespace and equivalent string escapes do not change the descriptor fingerprint; requirement-array order does. Results omit names, IDs, paths, supplied text, resolved RVAs, file offsets, PE timestamps, image bases, account data and live addresses. Errors use fixed codes.

Exit status is 0 for `static_contract_match`, 2 for `static_contract_mismatch`, and 1 for invalid input or refused file access. A mismatch can identify `symbol_absent`, `forwarded_export`, `rva_mismatch`, `span_invalid`, `span_not_file_backed`, `region_mismatch` or `span_hash_mismatch` by requirement index. Reports always retain `activation_authorized: false`, `engine_adapter_ready: false` and `game_tested: false`, including complete matches.

Core ABI, calling conventions, object layouts, RTTI, engine lifecycle/thread routing and semantic behavior remain unverified. The standalone runtime and bridge do not consume this report as permission to activate an adapter. No game address map or engine-call capability is enabled by this tool. The C++ contract implementation belongs to the inspector; the existing pure `NeonForge.Image.lib` metadata helper and runtime C ABI remain separate.
