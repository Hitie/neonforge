"""Reproducible, explicit exports of original source and the standalone SDK."""
import argparse
import hashlib
import json
import stat
import struct
import zipfile
from pathlib import Path

VERSION = '0.1.29-dev.1'
REQUIRED_BINARIES = ('neonforge.exe', 'NeonForge.Core.dll', 'NeonForge.Bootstrap.dll', 'NeonForge.Window.dll', 'nf_window_host.exe', 'nf_bootstrap_harness.exe', 'nf_console.exe', 'nf_example.dll', 'nf_consumer.dll', 'nf_winmm_probe.exe', 'nf_benchmark.exe', 'nf_typed_example.exe', 'nf_data_values_example.exe', 'nf_math_values_example.exe', 'nf_jobs_example.exe', 'nf_script_benchmark.exe', 'nf_data.exe', 'nf_resources.exe', 'nf_compiler.exe', 'nf_image.exe', 'nf_session_example.exe')
IMPORT_LIBRARIES = ('NeonForge.Core.lib', 'NeonForge.Bootstrap.lib', 'NeonForge.Image.lib')
ROOT_FILES = {'.gitattributes', '.clang-format', '.gitignore', 'CMakeLists.txt', 'build.ps1', 'README.md', 'CHANGELOG.md', 'LICENSE', 'THIRD_PARTY_NOTICES.md', 'CONTRIBUTING.md', 'SECURITY.md', '.github/CODEOWNERS', 'benchmarks/results/baseline.json', 'benchmarks/results/candidate.json'}
DIRECTORIES = {
    'src': {'.cpp', '.hpp', '.h'},
    'include': {'.h', '.hpp'},
    'examples': {'.c', '.cpp', '.h', '.hpp', '.json', '.lua', '.nfs'},
    'third_party/lua': {'.c', '.h', '.hpp', '.txt', '.json'},
    'tests': {'.c', '.cpp', '.h', '.hpp', '.py', '.js', '.def'},
    'tools': {'.py'},
    'docs': {'.md'},
    'schemas': {'.json'},
    'adapters': {'.json'},
    '.github': {'.yml', '.yaml', '.md'},
    'assets': {'.svg'},
    'benchmarks': {'.cpp'},
}


class PackageError(RuntimeError):
    pass


def _regular(path):
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or getattr(info, 'st_file_attributes', 0) & 0x400:
        raise PackageError('Export requires a regular file: ' + str(path))


def _export_path(root, path):
    try:
        relative = path.relative_to(root)
    except ValueError as error:
        raise PackageError('Export path is outside the selected source root') from error
    current = root
    for part in [None, *relative.parts]:
        if part is not None:
            current /= part
        info = current.lstat()
        if stat.S_ISLNK(info.st_mode) or getattr(info, 'st_file_attributes', 0) & 0x400:
            raise PackageError('Linked source path refused: ' + str(current))
    if not path.resolve().is_relative_to(root.resolve()):
        raise PackageError('Resolved export path escapes the source root')


def source_files(root):
    root = Path(root).absolute()
    _export_path(root, root)
    selected = []
    for name in ROOT_FILES:
        path = root / name
        if path.exists():
            _export_path(root, path)
            _regular(path)
            selected.append(path)
    for folder, extensions in DIRECTORIES.items():
        directory = root / folder
        try:
            directory.lstat()
        except FileNotFoundError:
            continue
        def walk(current):
            _export_path(root, current)
            if not current.is_dir():
                raise PackageError('Expected an original source directory: ' + str(current))
            for path in sorted(current.iterdir()):
                if path.name in {'__pycache__', '.git', '.vs', '.nf-settings'}:
                    continue
                _export_path(root, path)
                if path.is_dir():
                    walk(path)
                elif path.suffix in extensions:
                    _regular(path)
                    selected.append(path)
        walk(directory)
    return sorted(selected, key=lambda path: path.relative_to(root).as_posix())


def _native(path):
    if not path.is_file():
        raise PackageError('Required build artifact missing: ' + str(path))
    _regular(path)
    data = path.read_bytes()
    try:
        offset = struct.unpack_from('<I', data, 0x3c)[0]
        machine = struct.unpack_from('<H', data, offset + 4)[0]
        optional = struct.unpack_from('<H', data, offset + 24)[0]
        if data[:2] != b'MZ' or data[offset:offset + 4] != b'PE\0\0' or machine != 0x8664 or optional != 0x20b:
            raise ValueError('not a Windows x64 PE image')
    except (struct.error, ValueError) as error:
        raise PackageError('Invalid native build artifact: ' + str(path)) from error
    return data


def _zip(path, prefix, entries):
    with zipfile.ZipFile(path, 'w', compression=zipfile.ZIP_DEFLATED, compresslevel=6) as archive:
        for name, data in sorted(entries.items()):
            item = zipfile.ZipInfo(prefix + '/' + name, (2026, 11, 2, 0, 0, 0))
            item.compress_type = zipfile.ZIP_DEFLATED
            item.external_attr = 0o100644 << 16
            archive.writestr(item, data)
    with zipfile.ZipFile(path) as archive:
        if archive.testzip() is not None:
            raise PackageError('Archive integrity check failed')
    return {'name': path.name, 'bytes': path.stat().st_size, 'sha256': hashlib.sha256(path.read_bytes()).hexdigest()}


def _checksums(entries):
    return ''.join(hashlib.sha256(data).hexdigest() + '  ' + name + '\n' for name, data in sorted(entries.items())).encode('utf-8')


def build_distributions(source, build, output):
    source, build, output = Path(source).resolve(), Path(build).resolve(), Path(output).resolve()
    binaries = {name: _native(build / name) for name in REQUIRED_BINARIES}
    import_library = build / 'NeonForge.Core.lib'
    _regular(import_library)
    library_data = import_library.read_bytes()
    if not library_data.startswith(b'!<arch>\n'):
        raise PackageError('Invalid native import library: ' + str(import_library))
    bootstrap_library = build / 'NeonForge.Bootstrap.lib'
    _regular(bootstrap_library)
    bootstrap_library_data = bootstrap_library.read_bytes()
    if not bootstrap_library_data.startswith(b'!<arch>\n'):
        raise PackageError('Invalid bootstrap import library')
    image_library = build / 'NeonForge.Image.lib'
    _regular(image_library)
    image_library_data = image_library.read_bytes()
    if not image_library_data.startswith(b'!<arch>\n'):
        raise PackageError('Invalid image metadata static library')
    original = {}
    for path in source_files(source):
        _export_path(source, path)
        original[path.relative_to(source).as_posix()] = path.read_bytes()
    for required in ['.gitattributes', 'THIRD_PARTY_NOTICES.md', 'third_party/lua/LICENSE.txt', 'third_party/lua/UPSTREAM.json', 'LICENSE', 'include/neonforge/api.h', 'examples/manifests/provider.json', 'examples/manifests/consumer.json', 'docs/status.md']:
        if required not in original:
            raise PackageError('Required source file missing: ' + required)
    try:
        provenance = json.loads(original['third_party/lua/UPSTREAM.json'])
        expected = provenance['source_files_sha256']
        collected = {name.removeprefix('third_party/lua/'): data for name, data in original.items() if name.startswith('third_party/lua/') and Path(name).suffix in {'.c', '.h', '.hpp'}}
        if collected.keys() != expected.keys():
            raise ValueError('missing or unexpected Lua source')
        for name, data in collected.items():
            if hashlib.sha256(data).hexdigest() != expected[name]:
                raise ValueError('modified Lua source: ' + name)
    except (KeyError, ValueError, TypeError) as error:
        raise PackageError('Pinned dependency export verification failed: ' + str(error)) from error
    sdk = {
        'SDK-INFO.json': (json.dumps({'format':1,'product':'NEONFORGE Core','version':VERSION,'abi':1,'engine_adapter_ready':False,'game_tested':False},sort_keys=True,indent=2)+'\n').encode(),
        'runtime/neonforge.exe': binaries['neonforge.exe'],
        'runtime/NeonForge.Core.dll': binaries['NeonForge.Core.dll'],
        'runtime/NeonForge.Bootstrap.dll': binaries['NeonForge.Bootstrap.dll'],
        'runtime/NeonForge.Window.dll': binaries['NeonForge.Window.dll'],
        'runtime/nf_window_host.exe': binaries['nf_window_host.exe'],
        'runtime/nf_bootstrap_harness.exe': binaries['nf_bootstrap_harness.exe'],
        'runtime/nf_console.exe': binaries['nf_console.exe'],
        'runtime/nf_typed_example.exe': binaries['nf_typed_example.exe'],
        'runtime/nf_data_values_example.exe': binaries['nf_data_values_example.exe'],
        'runtime/nf_math_values_example.exe': binaries['nf_math_values_example.exe'],
        'runtime/nf_jobs_example.exe': binaries['nf_jobs_example.exe'],
        'runtime/nf_session_example.exe': binaries['nf_session_example.exe'],
        'runtime/nf_script_benchmark.exe': binaries['nf_script_benchmark.exe'],
        'runtime/nf_data.exe': binaries['nf_data.exe'],
        'runtime/nf_resources.exe': binaries['nf_resources.exe'],
        'runtime/nf_compiler.exe': binaries['nf_compiler.exe'],
        'tools/nf_image.exe': binaries['nf_image.exe'],
        'lib/NeonForge.Core.lib': library_data,
        'lib/NeonForge.Bootstrap.lib': bootstrap_library_data,
        'lib/NeonForge.Image.lib': image_library_data,
        'examples/mods/org.neonforge.example/plugin.dll': binaries['nf_example.dll'],
        'examples/mods/org.neonforge.consumer/plugin.dll': binaries['nf_consumer.dll'],
        'examples/mods/org.neonforge.example/manifest.json': original['examples/manifests/provider.json'],
        'examples/mods/org.neonforge.consumer/manifest.json': original['examples/manifests/consumer.json'],
        'tools/nf_winmm_probe.exe': binaries['nf_winmm_probe.exe'],
        'tools/nf_benchmark.exe': binaries['nf_benchmark.exe'],
        'LICENSE': original['LICENSE'],
        'THIRD_PARTY_NOTICES.md': original['THIRD_PARTY_NOTICES.md'],
        'third_party/lua/LICENSE.txt': original['third_party/lua/LICENSE.txt'],
    }
    for name, data in original.items():
        if name.startswith('include/'):
            sdk[name] = data
        elif name.startswith(('examples/native/', 'examples/scripts/', 'examples/sessions/', 'examples/data/', 'examples/resources/', 'examples/compiler/', 'examples/console/', 'examples/authoring/')):
            sdk[name] = data
        elif name.startswith(('docs/', 'schemas/', 'adapters/', 'benchmarks/results/')) or name in {'tools/forge.py', 'tools/authoring.py', 'tools/support_report.py', 'tools/startup_benchmark.py', 'tools/window_smoke.py', 'tools/window_control.py', 'tools/window_identity.py', 'tools/adapter_policy.py', 'tools/settings_migrations.py', 'tools/package_transactions.py', 'tools/benchmark.py', 'tools/game_audit.py', 'tools/data_store.py', 'tools/windows_files.py', 'tools/compiler_cache.py', 'tools/compiler_workspace.py'}:
            sdk[name] = data
    sdk['README.md'] = f'''# NEONFORGE Core {VERSION} — standalone SDK

One foundation. Build Night City.

This is a development SDK, not an installed Cyberpunk mod or a replacement for the six reference frameworks. Standalone Lua, typed data, symbolic resource composition and an original offline compiler are available. Engine hooks, TweakDB integration, archive mounting, game bytecode and game UI remain unavailable. Do not copy this package over your game's loaders.

Extract the complete directory and double-click Run-Demo.cmd. The original C and C++ plugins exchange a service, receive an event, execute a deferred task and persist their results under data/. No game installation is required. Windows x64 and the Microsoft Visual C++ x64 runtime are required; Python 3.10+ is needed for the developer tools, including data_store.py. Native runtime/data commands do not require Python.

Run runtime/nf_math_values_example.exe for inline float32 vector calls with no serialized payload. Lua vector2/vector3/vector4/quaternion/color values share the negotiated math transport; see docs/math-values.md.

Run runtime/nf_data_values_example.exe for capability-negotiated typed arrays/vectors crossing the native C call boundary. Lua data_value/data_table/data_json supply immutable structured values; see docs/compound-values.md.

Use --profile on standalone host runs for opt-in phase counters. Run python tools/startup_benchmark.py --sdk . --output startup-results.json for verified original native/Lua process cycles; see docs/host-profiling.md. Existing SDK data and output files are preserved.

Run-Typed-Demo.cmd demonstrates signature lookup and typed native invocation from C, preserving its result under data/typed-demo/. See docs/typed-calls.md for ownership, limits and build instructions using lib/NeonForge.Core.lib.

Run runtime/nf_jobs_example.exe for copied worker input and creating-thread completion through the negotiated jobs API. See docs/worker-jobs.md. Background work remains independent of game threads and engine services.

Run runtime/nf_session_example.exe for two original standalone session generations, scoped context expiration and cancellation of pending work. See docs/sessions.md and examples/native/session_cycle.c. Busy callbacks, workers and external service leases must drain before the next generation; this is not a game-session observer.

Run runtime/neonforge.exe run examples/sessions data/session-demo --ticks 3 for the original Lua session example. Explicit nf.session operations expire scoped callbacks/tasks/typed functions at the native generation boundary while ordinary Lua state remains. See docs/lua-sessions.md. Game-session observation remains unavailable.

Run runtime/nf_bootstrap_harness.exe for the original offline surrogate and callback-slot adapter. It verifies startup, frame routing, restoration and runtime release. See docs/bootstrap-harness.md. This is not a Cyberpunk loader or a machine-code hook implementation.

Run python tools/window_smoke.py --runtime runtime for actual DLL loading in the original hidden-window fixture, typed results and owner-thread cleanup. The bootstrap remains resident until that fixture exits. Game attachment is disabled; see docs/window-bridge.md.

Use python tools/adapter_policy.py <baseline> --image <offline-copy> --metadata <offline-copy> to compare identity-only baselines. Reports keep activation disabled and list required runtime evidence. See docs/adapter-policy.md.

Use tools/nf_image.exe inspect <offline-image> or span <offline-image> <decimal-rva> <decimal-length> --code for checked PE32+/AMD64 section and export metadata. Reports omit paths and symbol names; forwarded exports are never followed. The original C++20 helper is in lib/NeonForge.Image.lib; see docs/image-metadata.md. Static evidence does not establish a callable address or authorize activation.

Use tools/nf_image.exe verify <offline-image> <contract.json> to require exact image identity and every direct symbol/RVA, permission and byte hash. The shipped examples/native/image-contract.json has deliberate placeholder hashes. See docs/symbol-contracts.md. Index-only verification reports keep all activation/game readiness flags false.

Use tools/nf_image.exe unwind <offline-image> with an optional --rva <decimal> query for bounded v1 function-table and chained-unwind metadata inspection. The native helper and original examples/native/unwind_ranges.cpp are described in docs/unwind-metadata.md. No stack is unwound and no handler or input-image code is executed.

Use tools/nf_image.exe linkage <offline-image> with an optional --rva <decimal> query for ordinary unbound import/IAT and ABS/DIR64 structure checks. See docs/linkage-metadata.md and examples/native/linkage_ranges.cpp. Dependencies are never loaded/resolved, relocations are never applied, and reports omit names and pointer values.

Use runtime/nf_console.exe check examples/console/original-workbench.json to validate settings and bindings. Run-Workbench.cmd opens a self-contained offline UI preview with a rebindable Backslash menu key and a downloadable native command queue. See docs/developer-console.md. Edits remain local; no game connection or automatic persistence is enabled.

Use python tools/forge.py profiles --root <existing-offline-directory> to inspect package profiles. Named profiles, receipt-owned updates and automatic process-interruption recovery are described in docs/package-profiles.md. These are offline package tools; profile selection does not install a game bootstrap or launch a game.

Settings migrations persist recoverable local before/after images and preserve unknown fields. See docs/settings-migrations.md. The source package supplies tools/capability_coverage.py to check the complete narrow offline foundation map; see docs/offline-coverage.md. The source package also supplies tools/release_sdk.py for local build/test/archive qualification; see docs/local-releases.md. No release command uploads files.

Generate original native, Lua, data, resources, compiler or console projects with python tools/forge.py new <directory> --kind <kind> --id example.original --name "Original project". See docs/authoring.md for route commands and adaptation guidance. Use python tools/support_report.py . for a local support summary of known SDK artifacts; --runtime-report accepts an explicitly saved standalone-host report. It omits paths, logs, settings and environment details. See docs/support-reports.md.

Run-Lua-Demo.cmd loads the original Lua provider/consumer packages, resolves typed calls and saves their result under data/lua-demo/. See docs/scripting.md. The host embeds pinned Lua 5.5.1; its MIT license and attribution are included.

Run-Data-Demo.cmd previews an original typed database project, then prints its atomic offline result. See docs/data-model.md. This tool does not read or modify the game's database.

Use runtime\\nf_resources.exe plan examples\\resources\\original-packages.json to compose the original resource example. See docs/resources.md for dependency checks, localization, appearance rules and cache identity. This command builds an offline catalog; it does not mount game archives.

Use runtime\\nf_compiler.exe check examples\\compiler\\original-project.json to check the original compiler example. See docs/compiler.md. It emits typed IR, not game bytecode.

Use python tools/compiler_cache.py build examples/compiler/original-project.json compiler-cache --output example.nfc for validated artifacts and restart-persistent caching. The native pack, verify and unpack commands also work without Python.

Use python tools/compiler_workspace.py build examples/compiler/files/workspace.json compiler-cache --output file-example.nfc to build actual .nfs files. Replace build with watch for settled change polling and structured source diagnostics. See docs/compiler.md.

Commands:

    runtime\\neonforge.exe validate examples\\mods
    runtime\\neonforge.exe run examples\\mods data --ticks 3

SDK headers are under include/ and example source is under examples/native/. Set NEONFORGE_SDK to this extracted package root when building a generated project. API/status/tool documentation is under docs/. The complete source project is supplied in the separate source archive and at https://github.com/Hitie/neonforge . The repository's existing GPLv3 license is preserved.

SHA256SUMS.txt verifies every other file in this package. Standalone tests do not establish in-game functionality or performance.
'''.encode('utf-8')
    sdk['Run-Demo.cmd'] = b'@echo off\r\nsetlocal\r\npushd "%~dp0"\r\n"runtime\\neonforge.exe" run "examples\\mods" "data" --ticks 3\r\nset "nf_result=%ERRORLEVEL%"\r\necho.\r\nif not "%~1"=="--no-pause" pause\r\npopd\r\nexit /b %nf_result%\r\n'
    sdk['Run-Workbench.cmd'] = b'@echo off\r\nsetlocal\r\npushd "%~dp0"\r\n"runtime\\nf_console.exe" preview "examples\\console\\original-workbench.json" > "workbench.html"\r\nset "nf_result=%ERRORLEVEL%"\r\nif not "%nf_result%"=="0" goto done\r\nstart "" "%~dp0workbench.html"\r\n:done\r\npopd\r\nexit /b %nf_result%\r\n'
    sdk['Run-Typed-Demo.cmd'] = b'@echo off\r\nsetlocal\r\npushd "%~dp0"\r\n"runtime\\nf_typed_example.exe"\r\nset "nf_result=%ERRORLEVEL%"\r\necho.\r\nif not "%~1"=="--no-pause" pause\r\npopd\r\nexit /b %nf_result%\r\n'
    sdk['Run-Lua-Demo.cmd'] = b'@echo off\r\nsetlocal\r\npushd "%~dp0"\r\n"runtime\\neonforge.exe" run "examples\\scripts" "data\\lua-demo" --ticks 3\r\nset "nf_result=%ERRORLEVEL%"\r\necho.\r\nif not "%~1"=="--no-pause" pause\r\npopd\r\nexit /b %nf_result%\r\n'
    sdk['Run-Data-Demo.cmd'] = b'@echo off\r\nsetlocal\r\npushd "%~dp0"\r\n"runtime\\nf_data.exe" plan "examples\\data\\original-items.json"\r\nif errorlevel 1 goto done\r\n"runtime\\nf_data.exe" apply "examples\\data\\original-items.json"\r\n:done\r\nset "nf_result=%ERRORLEVEL%"\r\necho.\r\nif not "%~1"=="--no-pause" pause\r\npopd\r\nexit /b %nf_result%\r\n'
    original['SHA256SUMS.txt'] = _checksums(original)
    sdk['SHA256SUMS.txt'] = _checksums(sdk)
    output.mkdir(parents=True, exist_ok=True)
    result = {
        'version': VERSION,
        'status': 'standalone development SDK; game services unavailable',
        'source': _zip(output / f'NEONFORGE-Core-{VERSION}-Source.zip', f'NEONFORGE-Core-{VERSION}-Source', original),
        'sdk': _zip(output / f'NEONFORGE-Core-{VERSION}-Windows-x64-SDK.zip', f'NEONFORGE-Core-{VERSION}-SDK', sdk),
        'source_files': len(original) - 1,
        'sdk_files': len(sdk) - 1,
    }
    (output / 'SHA256SUMS.txt').write_text(''.join(result[key]['sha256'] + '  ' + result[key]['name'] + '\n' for key in ['source', 'sdk']), encoding='utf-8')
    (output / 'build-manifest.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source-dir', type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--output-dir', type=Path, required=True)
    args = parser.parse_args()
    try:
        print(json.dumps(build_distributions(args.source_dir, args.build_dir, args.output_dir), indent=2))
        return 0
    except (OSError, PackageError) as error:
        print('NEONFORGE packaging: ' + str(error))
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
