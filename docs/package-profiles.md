# Package profiles and interruption recovery

The original Forge package tools install, update and uninstall receipt-owned files in an existing offline directory. They support isolated named profiles and automatic recovery after a terminated manager process. Windows, a local fixed drive and Python 3.10+ are required. These operations have been exercised on original filesystem fixtures; they do not install a game bootstrap or qualify live-game deployment.

## Profiles

From an extracted SDK in PowerShell, create an empty test directory first:

```powershell
New-Item -ItemType Directory .\offline-install
python tools/forge.py profile-create testing --root .\offline-install
python tools/forge.py profile-select testing --root .\offline-install
python tools/forge.py profiles --root .\offline-install
python tools/forge.py install original-mod.zip --root .\offline-install --dry-run
python tools/forge.py install original-mod.zip --root .\offline-install
python tools/forge.py uninstall example.original --root .\offline-install
```

Profile names contain 1–48 lowercase letters, digits or hyphens and start with a letter. `default` retains the original `neonforge/mods` and `neonforge/receipts` locations. A named profile uses `neonforge/profiles/<name>/mods` and `receipts`. Its `settings` directory and other files outside receipt ownership are preserved.

Install/uninstall use the selected profile unless `--profile <name>` is supplied. Selection is durable metadata for the package tools. It does not copy files between profiles, redirect a running native host, launch anything or change game settings. The standalone host still needs an explicit mod directory. Profiles are created and selected explicitly; this version provides no profile deletion or clone command.

Dry runs are advisory, read-only snapshots. They do not initialize manager state or perform recovery. A pending transaction blocks a dry run; run `recover` or a normal mutation first. Normal mutations recover pending work under the manager lock, then recompute their ownership plan.

## Ownership and updates

Receipts record each package-relative file's SHA-256. A candidate may replace a file only when it matches the previous receipt. Unowned collisions and locally modified candidate files block an update. Uninstall removes matching owned files and retains modified files with residual ownership evidence. Missing files are tolerated; unrelated files and settings remain untouched. File/parent links, reparse paths, alternate streams, ambiguous names and hard-linked targets are refused by checked Windows file operations.

Every changed target has persisted before/after images and a format-2 journal before publication starts. Content verification and vacating an existing target use the same open handle; new content is published without replacing an unexpected destination. A terminal marker records the commit point. Unchanged content is skipped. The existing core C ABI and runtime settings APIs are unaffected.

The manager reserves `.manager.json`, an empty `.manager.lock`, `.transactions` and `.manager-init-*` under `neonforge`. These are internal ownership/recovery state. The process holds an OS file lock; an empty lock file remaining after exit is normal. Process termination releases the OS lock automatically. Do not remove a lock file to bypass a running manager.

## Recovery

```powershell
python tools/forge.py recover --root .\offline-install
```

An uncommitted transaction rolls back to its before images. A transaction with a valid terminal marker retains its completed outcome and finishes cleanup. Recovery can itself be interrupted and restarted. An exception after a durable commit can report a failed operation even though its content is committed; inspect the selected profile and receipt before retrying.

Before rollback, all journal paths, image hashes and current target states are checked. Unknown files, altered target bytes or damaged metadata block recovery and retain evidence. No force-recovery option is supplied. Resolve the specific mismatch from known original files or inspect the retained transaction manually; do not delete recovery evidence merely to make a command succeed. Legacy nonempty lock files and older unrecognized transaction directories also require review rather than automatic deletion.

Transactions are restricted to managed mod payloads, ownership receipts and profile/selection markers. They cannot address settings, manager internals or files outside the managed namespace. Recovery hashes detect corruption; they do not authenticate deliberate metadata rewriting by an account that can already modify the store. Cooperating managers are serialized; hostile same-account interference and hardware power-loss durability are outside this process-interruption qualification.

Limits: 10,002 changed targets, 256 MiB per file, 1 GiB total before/after images and 4 MiB journal metadata. Checked paths require a local fixed Windows drive and at most 240 characters. Package validation retains its own lower entry/size limits. Empty directories and unpublished initialization scratch files can remain after interruption; they are not installed payloads. Unknown files are preserved.

Automated acceptance includes real worker termination during image preparation, journal publication, payload replacement, commit and cleanup; restart during rollback; first install, update, uninstall and profile-marker changes; locked-manager conflicts, modified content, damaged images and extracted SDK execution. This evidence concerns process interruption on the tested Windows filesystem, not live game behavior or sudden power loss.
