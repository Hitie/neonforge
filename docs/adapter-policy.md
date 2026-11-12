# Offline adapter identity checks

`tools/adapter_policy.py` compares an identity-only Steam baseline with two selected offline files. It does not inspect the installed game automatically, open a target process, resolve an address, load a DLL or enable an adapter.

```powershell
python tools/adapter_policy.py adapters/steam-2.5-26161058.json --image <offline-executable-copy> --metadata <offline-address-metadata-copy>
```

The paths are selected inputs. Keep source copies separate from an installed game. Windows and Python 3.10+ are required. Checked inputs use local fixed-drive paths of at most 240 characters.

The checker accepts the existing [identity baseline format](../schemas/adapter-baseline.schema.json) with exact fields and readiness/tested flags set to `false`. Duplicate keys, unknown fields, unsupported formats, nonfinite values, malformed hashes/build versions and readiness claims are refused. Baseline input is limited to 16 KiB of UTF-8 without a BOM. Status text is bounded, must encode as scalar UTF-8 and cannot contain ASCII controls; it is not echoed.

Both input files remain open under checked read handles and pinned parent directories while hashes are captured. They must be nonempty, regular, single-link disk files without reparse components, at most 512 MiB each. The executable must have bounded Windows x64 PE executable headers; a DLL or other machine type is refused. SHA-256 is streamed in 64 KiB blocks and handle identity/size/modification values are checked before and after observation. Address metadata is opaque for this comparison: matching its hash does not validate any symbol or callable address.

The JSON report contains constant scope/status/reason codes, a canonical baseline fingerprint, observed hashes/byte counts and the x64 machine label. It omits paths, raw file/status contents, environment values, account details and timestamps. The fingerprint identifies the descriptor, including its status text; it does not authenticate its author or publisher.

Exit codes describe only this diagnostic comparison:

| Exit | Meaning |
| --- | --- |
| 0 | Both observed hashes match the accepted baseline |
| 2 | Accepted baseline and readable executable/metadata, with a hash mismatch |
| 1 | Invalid baseline, unsupported input or unavailable checked file |

Every result keeps `activation_authorized`, `engine_adapter_ready` and `game_tested` false. Core ABI observation, engine lifecycle/thread identity, RTTI readiness and call signatures remain unverified requirements even when both hashes match. ABI 1 is the current requirement, not an observation about the selected executable. A baseline edited to claim readiness is invalid before either input file is inspected.

This checker supplies a narrow foundation for later adapter policy. The runtime and original-window loader do not consume its JSON report as permission to activate an engine capability. Successful parsing, a matching hash, synthetic test evidence and self-declared readiness cannot establish game acceptance.
