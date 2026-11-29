# Recoverable settings migrations

`forge.py migrate-settings` preserves unknown JSON fields and performs simultaneous key renames and additive defaults. It now uses the checked transaction engine rather than a single temporary-file replacement. Python 3.10+ and Windows on a local fixed drive are required. Keep the relevant host closed during migration.

```powershell
python tools/forge.py migrate-settings data/settings/example.mod/preferences.json --from-version 1 --to-version 2 --renames '{"old_name":"new_name"}' --defaults '{"enabled":true}'
python tools/forge.py recover-settings --root data/settings/example.mod
```

Input, defaults/map data and migrated output are each bounded to 1 MiB. Versions must be exact nonnegative integers fitting uint32, with the target greater than the source. The document's integer `schema_version` must equal the source version. Destination collisions, invalid Unicode, nonfinite values, duplicate input keys or oversized data fail without changing the original settings bytes.

The CLI prints only migration status and the resulting schema version, so preserved settings values are not copied into command logs. The Python API retains the migrated dictionary return value for explicit programmatic use.

Recovery state lives under `.nf-settings` beside the settings files. A process-held parent lock serializes migration and recovery. Each registered file has an opaque child store whose descriptor records only its basename and opaque store identity. Before/after images can contain settings data and must remain private. The sidecar directory is excluded from source/SDK exports and version control. Do not publish it or delete it merely to bypass recovery.

All pending registered transactions in that parent directory recover before another migration. Uncommitted work restores its before image; committed work remains. Recovery can itself be restarted after process termination. A failure after commit may leave the target schema already advanced; use `recover-settings`, inspect the result and choose the appropriate next version rather than blindly repeating an outdated source version.

Unicode filenames, ordinary case variants and filesystem aliases are resolved using Windows ordinal comparison and file identity. Case-sensitive directory entries remain separate when their file identities differ. A file transaction may address only its registered basename; it cannot target another file, the sidecar or a parent directory. Linked, reparse, alternate-stream and hard-linked inputs are refused. Unknown or altered recovery state is retained and blocks progress.

Parent directories must already exist. Limits are 1,024 registered files and 2,048 state entries per parent; incomplete initialization evidence can remain after interruption. The checked Windows primitives also require paths of at most 240 characters, including state paths. Process-kill testing establishes the declared interruption behavior; sudden power loss, malicious same-account metadata rewriting and concurrent non-cooperating writers are not qualified.

The filename comparison uses the operating system's ordinal case rules; see [Microsoft's CompareStringOrdinal contract](https://learn.microsoft.com/en-us/windows/win32/api/stringapiset/nf-stringapiset-comparestringordinal). [Package transactions](design/package-transactions.md) describe the shared before/after-image and terminal-marker model.
