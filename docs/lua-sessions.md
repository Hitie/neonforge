# Lua session scopes

The standalone host offers `nf.script.lua.sessions` version 1 for explicit Lua session ownership. Packages requiring it should declare that capability alongside `nf.script.lua`. Existing `nf.on`, `nf.defer`, `nf.export`, `nf.call` and related operations keep their runtime lifetime. The new namespace uses the [native session contract](sessions.md); it does not observe game saves, menus or engine readiness.

| Function | Contract |
| --- | --- |
| `nf.session.info()` | Return `available`, phase string, exact unsigned `generation` and global scoped-context count. Does not create a context. |
| `nf.session.on(name, fn)` | Subscribe an event callback owned by the active generation. |
| `nf.session.defer(fn)` | Queue work owned by that generation. |
| `nf.session.export(name, resultKind, argumentKinds, fn)` | Publish a typed function until that generation closes. |
| `nf.session.emit(name, payload)` | Emit with a scoped sender; normal and scoped listeners share the same event topics. |
| `nf.session.call(name, ...)` | Make a typed call with a scoped caller and copied result. |
| `nf.session.signature(name)` | Query a typed signature using that scoped caller. |
| `nf.session.off(handle)` / `nf.session.cancel(handle)` | Remove an owned event/task handle; aliases of ordinary `nf.off` / `nf.cancel`. |

Phase strings are `idle`, `active`, `closing` and, for an embedding without this extension, `unavailable`. Use `tostring(info.generation)` to preserve all 64 bits. A session operation that needs ownership requires Active and creates at most one lazy context per script/generation. Read-only info never creates one. Script globals and ordinary registrations survive generation changes. No controller, begin/end operation or raw context identity is exposed to Lua.

```lua
local session = nf.session.info()
if session.available and session.state == 'active' then
    nf.session.on('example.changed', function(payload)
        nf.session.defer(function()
            nf.log('Scoped work completed')
        end)
    end)
end
```

Native session end removes queued work and registrations. A callback already executing may finish; the native controller receives Busy until it returns. New scoped registrations/calls are refused while Closing/Idle, and stale event/task handles return false when removed. Handles cannot revive in a later generation. Settings written through ordinary `nf.settings_write` retain their usual persistence behavior.

The Lua adapter retires expired registry references at scoped operations, registration/removal and host execution/statistics/health safepoints. Active callback records stay retained until safe to retire, including exported string/byte storage until the native result is copied. Self-removal unregisters the callback immediately while deferring its storage cleanup. References then become eligible for Lua garbage collection; no immediate Lua/process memory return is promised. Registered and deferred-retirement records share the existing per-script binding-map bound. A task being invoked is held separately until it returns, under the existing nesting limit.

Unloading, reloading or faulting a script closes both its normal and scoped contexts before destroying its Lua state. Reloading creates fresh ownership and cannot restore old queued work. One script's failure does not fault other Lua states. Instruction/memory limits and typed-value contracts still apply. Lua worker jobs, automatic session-start/end observers and game transitions are not added by this namespace.

Session snapshots use a maintained native count; Lua skips binding-map reconciliation when phase/generation are unchanged and no retired callbacks remain. Ordinary primitive typed calls do not acquire this new reconciliation path. These implementation choices avoid repeated scans; they are not a measured game-performance comparison.

Run the original SDK example from its root:

```powershell
runtime/neonforge.exe run examples/sessions data/session-demo --ticks 3
```

It round-trips a full-width unsigned value through a scoped export and writes a small original settings document from a deferred scoped callback. Source is under `examples/sessions/org.neonforge.lua.sessions`. Native tests exercise nested end while returning a string, selected callbacks, self-removal, fault/reload/unload, repeated generations, quota reclamation and independently modelled resource counts. Extracted-SDK checks use the shipped host and source example. This remains standalone evidence.

C++ embedders can append a validated `nf_session_api*` after `ScriptLimits` when constructing `ScriptHost`. The pointer/table must remain valid for the host's lifetime. Omitting it preserves ordinary Lua behavior: `info().available` is false and scoped operations raise a catchable error. A malformed optional table/snapshot is refused. All ScriptHost operations still require its creating thread.
