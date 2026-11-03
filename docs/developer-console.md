# Developer console and workbench

`nf_console.exe` supplies original offline settings validation, shortcut routing and a JSON-line developer console. The separate workbench previews those controls in a self-contained browser tab. Both work without a game installation. No game input, overlay or engine commands are available.

In the extracted SDK, double-click `Run-Workbench.cmd`. This creates `workbench.html` beside the launcher and opens it in the default browser. Press `\` (`Backslash`) or choose Open menu. Settings, key bindings and the native command queue have separate panels. Choose Rebind and press a shortcut; Escape cancels capture. Typing in a field suspends shortcuts. Browser or operating-system reserved shortcuts can remain unavailable to the preview.

Edits stay in that tab. Download commands, then apply them through `nf_console run`. The browser queues commands; the native console validates and executes them. There is no automatic disk saving, shared runtime settings connection or game connection. The original example's preference values demonstrate schema types; they do not change core diagnostics or preview sizing.

## Native commands

From the SDK directory in PowerShell:

```powershell
.\runtime\nf_console.exe check .\examples\console\original-workbench.json
.\runtime\nf_console.exe describe .\examples\console\original-workbench.json
'{"op":"snapshot"}' | .\runtime\nf_console.exe run .\examples\console\original-workbench.json
Get-Content .\neonforge-console-commands.jsonl | .\runtime\nf_console.exe run .\examples\console\original-workbench.json
```

Use a UTF-8-capable terminal when piping non-ASCII text. `preview <project>` emits self-contained UTF-8 HTML to stdout. The supplied launcher handles file redirection without a PowerShell encoding conversion. Project paths are explicit; the console never writes a settings file by itself.

Each input line is a command object; each output line is `{"ok":true,"result":...}` or `{"ok":false,"error":...}`. Invalid commands leave configuration unchanged and processing continues. Exit code 0 means every command succeeded, 1 indicates invalid input or command failure, 2 indicates invalid CLI arguments, and 3 indicates an output failure. Errors do not echo command text or project paths.

| Operation | Fields beyond `op` | Result |
| --- | --- | --- |
| `help` | None | Supported operation names |
| `list` | None | Settings/actions and current values |
| `get` | `id` | Current setting value |
| `set` | `id`, `value` | Validated setting value |
| `reset` | `id` | Default setting value |
| `bind` | `id`, `chord` (string or null) | Configuration snapshot |
| `snapshot` | None | Format, values and bindings |
| `restore` | `snapshot` | Atomically restored configuration |
| `menu` | `visible` (boolean) | Menu visibility |
| `focus` | `focused` (boolean) | Focus state; clears held keys |
| `key` | `code`, `pressed`; optional `modifiers`, `repeat`, `text_entry` | Fired action IDs and menu visibility |

Save a snapshot result explicitly if needed. To restore it in a new process, send `{"op":"restore","snapshot":...}`. Snapshot restore starts from project defaults and applies listed overrides; unknown IDs, invalid values and conflicting chords reject the entire restore. Snapshots do not include focus, held keys or menu visibility. A new process starts focused with the menu closed.

## Project format

See `examples/console/original-workbench.json`. Format 1 accepts optional `title`, `settings` and `actions`. IDs are dot-separated lowercase segments starting with a letter; subsequent segment characters may also be digits or underscore. Unknown fields and duplicate IDs are rejected.

| Setting type | Additional schema fields | Accepted values |
| --- | --- | --- |
| `boolean` | `default` | JSON true/false |
| `integer` | `default`, `min`, `max` | Exact decimal integer tokens within ±9,007,199,254,740,991 |
| `number` | `default`, `min`, `max` | Finite JSON numbers inside inclusive bounds |
| `string` | `default`, `max_bytes` | Valid UTF-8, no NUL; at most the declared byte count |
| `enum` | `default`, `choices` | One of 1–64 unique declared strings |

Every setting also needs `id`, `label` and `type`. Actions need `id`, `label`, `scope` and `binding`. The mandatory `core.menu` action is added with global scope and `Backslash` if omitted; it cannot be unbound. Other actions can use null bindings.

Chords combine `Ctrl`, `Alt` and `Shift` with a physical code such as `KeyI`, `Digit1`, `F10` or `Backslash`. Modifier order is canonicalized; duplicates fail. Supported codes include `KeyA`–`KeyZ`, `Digit0`–`Digit9`, `F1`–`F24`, Space/Tab/Enter/Escape, navigation keys and the punctuation codes listed in the native model. These codes are distinct from keyboard-layout glyphs.

Scopes are `global`, `gameplay` and `menu`. The same chord may serve one gameplay action and one menu action. Equal chords conflict within a scope, or whenever either action is global. Host input dispatches only on a fresh key-down. Repeats, held keys, text entry and unfocused input do not dispatch. Bind/restore and focus commands clear held keys. A game adapter must later supply trustworthy focus and physical-key events.

The native model lives in `src/developer_model.hpp/.cpp` in the source package. It is a standalone C++ component using the original JSON library, not an extension of the published core C ABI. Its methods belong to the creating thread. It is not yet connected to Lua or runtime settings persistence.

Limits and lifecycle rules are in the [design contract](design/developer-console.md). The emitted preview controller also has a browser-independent test using Node.js when available; it checks input edges, rebinding, native command replay and queue reset/limits. This does not replace a visual/browser acceptance check. [Capability status](status.md) distinguishes these offline tools from pending game integration.
