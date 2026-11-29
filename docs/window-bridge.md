# Windows message bridge

The development SDK contains an original Windows x64 DLL bridge and hidden-window fixture. It demonstrates real cross-process DLL loading, Core initialization outside the Windows loader callback, owner-thread work and controlled Core shutdown. It does not attach to Cyberpunk or enable an engine capability.

From an extracted SDK, run:

```powershell
python tools/window_smoke.py --runtime runtime --cycles 3
```

The runner creates only its own `nf_window_host.exe` process. It has no PID or arbitrary-process argument. Each cycle initializes Core, exchanges the integer `42` through the typed C API, executes eight deferred callbacks and releases its context and runtime. Its JSON output contains results and cleanup flags, without paths, process IDs, environment values or timestamps. Temporary fixture data is removed after that process exits. Python 3.10+ and the Windows x64 VC++ runtime are required.

## Loading and identity

The controller checks that the fixture process, executable path, window class and owning thread agree before installing a thread-specific `WH_GETMESSAGE` hook. The DLL handles only its registered thread message with the matching cookie, request sequence and one pending command. Other window messages continue through the hook chain unchanged. This is Windows message dispatch, not an engine frame or render hook.

`DllMain` records the module handle and disables unneeded thread notifications. Core loading, hashing, initialization and shutdown occur from the hook callback outside `DllMain`. The bridge negotiates the existing C and typed APIs without a static Core import.

The target checks its own executable name/path, window/thread ownership, controller process creation time, session and account SID, and mapping owner. It streams SHA-256 over the executable and sibling Core DLL in 64 KiB blocks, with a 512 MiB image limit, x64 PE checks, regular-file and link checks, and stable handle metadata. The verified file handles refuse write/delete sharing through Core loading. These hashes bind the fixture to the selected local artifacts; they are not signatures or protection against malicious same-account code.

## Control and lifetime

The internal versioned mapping contains fixed-width values and bounded UTF-16 paths, with no process pointers. The controller creates it exclusively with a current-account DACL. Malformed records, incomplete paths, invalid identities and stale messages do not start Core. A copied configuration remains immutable throughout an attachment; a change triggers cleanup using the original configuration.

A successful stop closes and releases the context, checks ordinary and typed resource counters, destroys the runtime and releases the Core module. Failed cleanup retains the module and reports that responsibility; a later stop can retry. Controller process loss triggers owner-thread cleanup through a Windows timer while the fixture continues dispatching messages. A hung or stopped message loop cannot provide that cleanup guarantee. Forced target exit is not graceful-shutdown evidence.

The bridge DLL is deliberately pinned until process termination because hook callbacks can still be executing after hook removal. Core can unload after verified cleanup; the bridge itself remains mapped until the fixture exits. The report distinguishes these states. A terminal command includes a bounded window-thread barrier before the controller reuses the mapping.

The shipped runner uses `tools/window_control.py` to own each attachment request stream. A timeout retains the pending sequence and control resources. `retry_pending()` can post the same wake at most three times; it does not create another request or repeat a completed operation. Overlapping commands are refused. A malformed/torn snapshot, unknown process status, wrong owner thread or unexpected work count blocks normal work until cleanup is resolved.

Stop acknowledgment must report zero Core resources and pass a bounded `WM_NULL` window-thread barrier. A partially completed parent-side release retries from that verified state without reading unmapped control memory or sending another runtime command. Target process exit permits controller-handle release but does not count as verified Core destruction. The controller's transport interface has no process-termination method. The smoke harness separately owns and closes only the fixture it created.

Each requested cycle starts a new controller on the same fixture process. The previous mapping and hook are released first, and executable/window/thread ownership is checked again before the next attachment. The smoke report fields and native ABI remain unchanged.

`tools/window_identity.py` pins the spawned process and its selected thread with query/synchronize handles, records their creation identities, and holds checked host/Core file handles through the attachment. File identity includes SHA-256, file index, volume, size and modification value. Writes and renames are refused while the files are pinned. Each work request verifies the bound process, live thread, account/session/integrity context, image identity and window class/ownership again. The fixed-drive path limit for these checked handles is 240 characters.

Target preflight can refuse a new request before the control record is written. The controller distinguishes that refusal from an uncertain posted request, so the original live thread can still receive a stop. Cleanup does not adopt a replacement window or thread; loss of the original cleanup route retains responsibility. Raw paths, SIDs, process/thread/window IDs and creation values are not added to smoke output or default descriptor displays. These are local identity checks, not a sandbox against malicious same-account code.

The handle and token checks use Microsoft's documented [handle duplication](https://learn.microsoft.com/en-us/windows/win32/api/handleapi/nf-handleapi-duplicatehandle), [thread creation times](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getthreadtimes) and [token information](https://learn.microsoft.com/en-us/windows/win32/api/securitybaseapi/nf-securitybaseapi-gettokeninformation) APIs. A matching identity does not establish engine readiness or enable game attachment.

## Qualification boundary

Source tests exercise owner-thread work, malformed/truncated mappings, changed image/Core hashes, wrong paths and controller identity, nonterminated paths, stale cookies/sequences, mapping release, ordinary message delivery, repeated sessions, incompatible APIs, failed context creation, cleanup retry and controller loss. A separate identity fixture accepts an original image larger than the game executable and refuses hard links, invalid images and oversized files. Extracted SDK checks run the shipped smoke command again.

This does not establish allocator/RTTI readiness, an engine-thread identity, early type registration, input capture, rendering or game compatibility. A separate exact-build controller, isolated game-load checks and validated engine adapters are still required before a game capability can be enabled.

The lifetime rules follow Microsoft's documentation for [DLL initialization](https://learn.microsoft.com/en-us/windows/win32/dlls/dynamic-link-library-best-practices), [thread hooks](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowshookexw), [hook removal](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-unhookwindowshookex), [module pinning](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-getmodulehandleexw) and [message timers](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-settimer).
