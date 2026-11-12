# Original project starters

Forge generates original projects for six offline authoring routes. Python 3.10+ and Windows on a local fixed drive are required. Native compilation also needs CMake 3.25+ and an x64 C toolchain. The extracted SDK supplies headers, binaries, Lua runtime and developer tools.

```powershell
python tools/forge.py new mods/Hello --kind native --id example.hello --name "Hello example"
```

`--kind` defaults to `native`. Every project includes `project.json` and a short README. Native/Lua projects also include a loadable standalone manifest. The project catalog in `examples/authoring/original-projects.json` lists original starter identities.

| Kind | Main generated files | Offline check |
| --- | --- | --- |
| `native` | `src/plugin.c`, `CMakeLists.txt`, `manifest.json` | Build the DLL against SDK headers, then run it in the standalone host |
| `lua` | `init.lua`, `helpers.lua`, `manifest.json` | Run in the standalone host; exercises local modules, events, deferred work and settings |
| `data` | `data.json` | `runtime/nf_data.exe checkpoint <project>/data.json` |
| `resources` | `resources.json` | `runtime/nf_resources.exe plan <project>/resources.json` |
| `compiler` | `workspace.json`, `src/main.nfs` | Build a validated compiler artifact with the workspace tool |
| `console` | `console.json` | `runtime/nf_console.exe check <project>/console.json` |

IDs use lowercase dotted segments, with letters/digits/hyphens as described by the manifest contract. Display names are limited to 256 UTF-8 bytes and exclude control characters. The console title fits its separate 128-byte display limit; its full name remains in project metadata. The original console setting ID is `example.enabled`, ready to replace with a suitable namespace.

## Native and Lua walkthrough

Generate the native project under `mods/Hello`. In PowerShell, replace `<SDK>` with the extracted SDK directory:

```powershell
cmake -S mods/Hello -B mods/Hello/build -A x64 -DNEONFORGE_SDK=<SDK>
cmake --build mods/Hello/build --config Release
Copy-Item mods/Hello/build/Release/plugin.dll mods/Hello/plugin.dll
runtime/neonforge.exe run mods data --ticks 3
```

The native example writes `{"schema_version":1,"answer":42}` through its owned settings API and logs completion. Its generated build enables control-flow/CET flags on MSVC. The same original result is produced by a generated Lua project:

```powershell
python tools/forge.py new lua-mods/Hello --kind lua --id example.lua.hello --name "Lua example"
runtime/neonforge.exe run lua-mods data --ticks 3
```

Check `data/settings/<mod-id>/result.json`. Standalone package manifests select native/Lua startup, dependencies and required capabilities; keep unsupported game calls out of startup. When packaging a built native example, include its manifest, DLL and required owned assets. Build products, settings and private notes do not belong in the mod payload.

## Data, resource, compiler and console walkthrough

Generate each project with the corresponding kind. Data creates an original typed record whose answer is the exact unsigned value `42`. The resource catalog composes an original text resource. These tools emit offline state/catalog data; they do not change engine databases or mount game archives.

For a compiler project:

```powershell
python tools/forge.py new compiler-example --kind compiler --id example.compiler --name "Compiler example"
python tools/compiler_workspace.py build compiler-example/workspace.json compiler-cache --output example.nfc
runtime/nf_compiler.exe verify example.nfc
```

The generated function returns `21 * 2` in the original language. Its artifact contains validated typed IR, not game-script bytecode. For a console project, `check` validates settings/bindings and `preview` emits the offline browser workbench. The default menu key is rebindable `Backslash`.

## Adapting a mod to the new API

Preserve a source copy of the existing mod, identify its pure logic/data and list every engine-dependent call separately. Choose the authoring route for the portable portion and implement a small original acceptance example first. Existing framework APIs do not run unchanged through these starters.

Use a context's owned callbacks/services/jobs and close/release contracts rather than unmanaged process-global handles. Declare required capabilities in native/Lua manifests so unavailable services fail preflight. Keep settings schema versions explicit; the separate settings-migration command can preserve unknown fields during an offline migration. Game lifecycle, input/overlay, reflection, database/resource adapters and bytecode acceptance still require later integration evidence.

See [native API](api.md), [scripting](scripting.md), [worker jobs](worker-jobs.md), [data model](data-model.md), [resources](resources.md), [compiler](compiler.md) and [developer console](developer-console.md) for exact contracts. [Support reports](support-reports.md) provide an explicitly generated summary for troubleshooting.

## Generation and ownership

The destination must be absent. Projects are written to a unique sibling staging directory, validated and published through a checked directory handle without replacing an existing destination. Existing files and linked parents are refused. If generation fails, the destination remains unpublished and staging evidence may remain under `.nf-project-*`; inspect it before removing it. Successful output lists only project-relative files and omits the absolute destination path. Generation is local and does not install or launch a project.
