# Original package and developer tools

`tools/forge.py` uses Python's standard library. The runtime itself does not use Python. Packages may declare native DLL or Lua entries; the [project generator](authoring.md) supplies six original authoring routes. Validating a manifest does not guarantee its executable code is safe or implements its claims. The separate [support summary](support-reports.md) omits paths, logs and environment data.

## Full read-only inventory

```powershell
python tools/game_audit.py "C:/path/to/Cyberpunk 2077" --output "C:/path/outside-game/game-inventory.json"
```

This separate tool enumerates regular files, computes a full SHA-256 for each, records bounded header signatures and reports known loader/mod-directory markers. Linked/reparse paths are refused rather than followed. Traversal/read errors and detected file changes make the report incomplete. Report output must be outside the game directory. No file from the game is modified or executed.

An error-free inventory establishes a local comparison baseline, not publisher/depot authenticity, absence of every possible mod, or game compatibility. Filesystem changes during traversal are not atomically snapshotted; close game/update/package processes for a useful baseline. Link checks are not a sandbox against a hostile concurrent local process. Keep per-file inventories local unless deliberately sharing diagnostics; no game contents or user-specific inventory are included in repository exports.

```powershell
python tools/forge.py new work/MyMod --id com.example.mymod --name "My Mod"
python tools/forge.py inspect MyMod.zip
python tools/forge.py install MyMod.zip --root C:/Developer/ScratchProfile --dry-run
python tools/forge.py install MyMod.zip --root C:/Developer/ScratchProfile
python tools/forge.py uninstall com.example.mymod --root C:/Developer/ScratchProfile --dry-run
```

Generate C source and build it with the shipped header. Set `NEONFORGE_SDK` to the SDK root when configuring the generated CMake project. Put the built `plugin.dll` beside `manifest.json`, then validate its containing mods directory with `neonforge validate` before loading.

Packages contain a root `manifest.json`, its declared relative DLL or Lua entry and other owned files. Use a ZIP with relative forward-slash paths. Links, encrypted entries, path traversal, Windows device names, streams and case-colliding names are refused. Limits are 10,000 entries, 256 MiB per file and 512 MiB total uncompressed data. Schema validation checks nested dependency/capability types, versions and fields before file mutation.

The default profile confines packages to `<root>/neonforge/mods/<mod-id>` and receipts to `<root>/neonforge/receipts`. Named profiles use separate mod/receipt directories. Updates reject modified or unowned replacement targets. Uninstall removes only matching owned hashes; modified and untracked files are preserved. See [package profiles and recovery](package-profiles.md) for selection and Windows filesystem requirements.

## Interruption recovery

Package changes use persisted before/after images, a format-2 journal and terminal markers. Normal mutations recover interrupted work before planning their changes. `python tools/forge.py recover --root <offline-directory>` runs recovery explicitly. Tests terminate actual worker processes during preparation, publication, commit, rollback and cleanup. Modified targets or damaged/unknown recovery state block changes and retain evidence. An empty `.manager.lock` file is normal; its OS lock is released by process exit. Older lock/journal formats require manual review. Do not mutate loaded native-module files. Hardware power loss and hostile same-account interference remain outside this qualification.

## Settings migration

```powershell
python tools/forge.py migrate-settings data/settings/com.example.mymod/preferences.json --from-version 1 --to-version 2 --renames '{"old_name":"new_name"}' --defaults '{"enabled":true}'
```

Run with the relevant host/game closed. The tool checks `schema_version`, rejects destination collisions and preserves unknown fields. [Recoverable settings migration](settings-migrations.md) persists before/after images and recovers interrupted work before the next migration. Use `recover-settings --root <settings-directory>` explicitly when needed. It does not coordinate a live settings writer. [Local release qualification](local-releases.md) builds and verifies new candidate directories without uploading them.

## Exact-build doctor

For selected offline PE32+/AMD64 files, `nf_image inspect <image>` reports bounded section/export metadata, and `nf_image span <image> <decimal-rva> <decimal-length> --code` requires nonwritable file-backed code. The SDK places it under `tools/`; source builds place it alongside the runtime. See [image metadata](image-metadata.md) for file checks, C++ helper ownership and static-evidence limits.

```powershell
python tools/forge.py doctor "C:/Program Files (x86)/Steam/steamapps/common/Cyberpunk 2077"
```

The included baseline identifies the scanned Steam 2.5 build. The doctor hashes the executable/address file, parses PE sections, compares timestamps and counts address collisions. It reads local files and prints metadata; it does not upload game data, alter files or enable hooks. A matching baseline deliberately still reports `engine_adapter_ready: false` and `game_tested: false`.
