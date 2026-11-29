"""File-based original compiler projects and settled content watching."""
import argparse
from decimal import Decimal, DecimalException
import json
from pathlib import Path
import re
import sys
import time
import compiler_cache as cache
from forge import _safe, ForgeError

files = cache.files


class WorkspaceError(RuntimeError):
    def __init__(self, code, message, span=None, retryable=False):
        super().__init__(message)
        self.diagnostic = {'code': code, 'message': message[:2048], 'span': span}
        self.retryable = retryable


class Snapshot:
    def __init__(self, inputs, source):
        self.inputs, self.source = inputs, source
        self.signature = cache.digest(source)

    def recheck(self):
        try:
            for path, original in self.inputs.items():
                if files.read(path, max(65536, len(original))) != original:
                    raise WorkspaceError('changed', 'workspace inputs changed during compilation', retryable=True)
        except (cache.CacheError, OSError) as error:
            raise WorkspaceError('changed', 'workspace inputs became unavailable during compilation', retryable=True) from error


def _pairs(items):
    result = {}
    for key, value in items:
        if key in result: raise ValueError('duplicate key')
        result[key] = value
    return result


def _invalid_constant(value):
    raise ValueError('invalid JSON number')


def read_workspace(path):
    try:
        path = files.absolute(path)
        raw = files.read(path, 65536)
    except (cache.CacheError, OSError) as error:
        raise WorkspaceError('manifest', 'workspace manifest unreadable or exceeds 64 KiB') from error
    try:
        manifest = json.loads(raw.decode('utf-8'), object_pairs_hook=_pairs, parse_float=Decimal,
                              parse_constant=_invalid_constant)
        if type(manifest) is not dict or set(manifest) != {'format', 'files'}:
            raise ValueError('manifest fields')
        if type(manifest['format']) not in (int, Decimal) or manifest['format'] != 1:
            raise ValueError('manifest version')
        paths = manifest['files']
        if type(paths) is not list or not 1 <= len(paths) <= 64:
            raise ValueError('source file count')
        seen = set()
        for relative in paths:
            if not isinstance(relative, str) or not re.fullmatch('[a-z0-9._/-]+', relative) or not relative.endswith('.nfs'):
                raise ValueError('source path')
            _safe(relative)
            if relative in seen: raise ValueError('duplicate source path')
            seen.add(relative)
    except (ValueError, TypeError, UnicodeError, RecursionError, ForgeError, DecimalException) as error:
        raise WorkspaceError('manifest', 'invalid workspace schema, version or source paths') from error
    inputs, sources, total = {path: raw}, [], 0
    for relative in sorted(paths):
        source_path = path.parent.joinpath(*relative.split('/'))
        try:
            data = files.read(source_path, 1048576)
        except (cache.CacheError, OSError) as error:
            raise WorkspaceError('source', 'source unreadable, linked or too large: ' + relative) from error
        total += len(data)
        if total > 1048576: raise WorkspaceError('limit', 'workspace source exceeds 1 MiB')
        try: text = data.decode('utf-8')
        except UnicodeError as error:
            raise WorkspaceError('encoding', 'source must be UTF-8: ' + relative) from error
        inputs[source_path] = data
        sources.append({'path': relative, 'source': text})
    source = json.dumps({'format': 1, 'files': sources}, sort_keys=True, separators=(',', ':'), ensure_ascii=False).encode('utf-8')
    if len(source) > 1048576: raise WorkspaceError('limit', 'generated compiler project exceeds 1 MiB')
    return Snapshot(inputs, source)


def build_snapshot(snapshot, directory, output, compiler=None):
    try:
        result = cache.build_bytes(snapshot.source, directory, output, compiler,
                                   _inputs=tuple(snapshot.inputs), _check=snapshot.recheck)
        return {'status': 'built', **result}
    except cache.InvalidArtifact as error:
        try:
            diagnostic = json.loads(str(error))
            if set(diagnostic) != {'code', 'message', 'span'} or not isinstance(diagnostic['message'], str):
                raise ValueError('invalid native diagnostic')
        except (ValueError, TypeError):
            raise WorkspaceError('compile', 'native compiler rejected the project') from error
        raise WorkspaceError(diagnostic['code'], diagnostic['message'], diagnostic['span']) from error
    except (cache.CacheError, OSError, ValueError) as error:
        raise WorkspaceError('build', 'compiler build or output publication failed', retryable=True) from error


def build_workspace(path, directory, output, compiler=None):
    return build_snapshot(read_workspace(path), directory, output, compiler)


class Watcher:
    def __init__(self, path, directory, output, compiler=None, settle=.5):
        if not .01 <= settle <= 60: raise WorkspaceError('options', 'settle interval must be 10..60000 ms')
        self.path, self.directory, self.output, self.compiler = path, directory, output, compiler
        self.settle = settle
        self.pending = self.finished = self.last_error = None
        self.since = self.retry = 0

    def _error(self, error):
        event = {'status': 'error', 'diagnostic': error.diagnostic}
        key = json.dumps(event, sort_keys=True)
        if key == self.last_error: return None
        self.last_error = key
        return event

    def poll(self, now=None):
        now = time.monotonic() if now is None else now
        try: snapshot = read_workspace(self.path)
        except WorkspaceError as error:
            self.pending = self.finished = None
            return self._error(error)
        if snapshot.signature != self.pending:
            self.pending, self.since, self.retry = snapshot.signature, now, 0
            self.last_error = None
            return None
        if self.finished == snapshot.signature or now - self.since < self.settle or now < self.retry:
            return None
        try: result = build_snapshot(snapshot, self.directory, self.output, self.compiler)
        except WorkspaceError as error:
            if error.retryable: self.retry = now + max(1, self.settle)
            else: self.finished = snapshot.signature
            return self._error(error)
        self.finished, self.last_error = snapshot.signature, None
        return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', choices=('build', 'watch'))
    parser.add_argument('workspace')
    parser.add_argument('cache')
    parser.add_argument('--output', required=True)
    parser.add_argument('--compiler')
    parser.add_argument('--poll-ms', type=int, default=250)
    parser.add_argument('--settle-ms', type=int, default=500)
    parser.add_argument('--iterations', type=int, default=0)
    args = parser.parse_args()
    try:
        if args.command == 'build':
            print(json.dumps(build_workspace(args.workspace, args.cache, args.output, args.compiler), sort_keys=True), flush=True)
        else:
            if not 10 <= args.poll_ms <= 60000 or args.iterations < 0:
                raise WorkspaceError('options', 'invalid polling interval or iteration limit')
            watcher = Watcher(args.workspace, args.cache, args.output, args.compiler, settle=args.settle_ms/1000)
            count = 0
            while not args.iterations or count < args.iterations:
                event = watcher.poll()
                if event: print(json.dumps(event, sort_keys=True), flush=True)
                count += 1
                if not args.iterations or count < args.iterations: time.sleep(args.poll_ms/1000)
        return 0
    except KeyboardInterrupt:
        return 0
    except WorkspaceError as error:
        print(json.dumps({'status': 'error', 'diagnostic': error.diagnostic}, sort_keys=True), file=sys.stderr)
        return 1


if __name__ == '__main__': raise SystemExit(main())
