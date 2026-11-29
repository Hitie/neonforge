"""Validated compiler artifacts and a local Windows content cache."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import uuid
import windows_files as files

CacheError = files.FileError
ARTIFACT_LIMIT = 20 * 1048576


class InvalidArtifact(CacheError):
    pass


def digest(data):
    return hashlib.sha256(data).hexdigest()


class NativeCompiler:
    def __init__(self, executable):
        self.executable = files.absolute(executable)
        self.identity = digest(files.read(self.executable, 32 * 1048576))

    def unchanged(self):
        if digest(files.read(self.executable, 32 * 1048576)) != self.identity:
            raise CacheError('compiler changed during cache operation')

    def _run(self, mode, data, limit):
        if not isinstance(data, bytes) or len(data) > limit:
            raise CacheError('compiler input byte limit')
        self.unchanged()
        try:
            run = subprocess.run([str(self.executable), mode, '-'], input=data, capture_output=True, timeout=60)
        except (OSError, subprocess.TimeoutExpired) as error:
            raise CacheError('native compiler could not complete') from error
        self.unchanged()
        if run.returncode:
            kind = InvalidArtifact if run.returncode == 1 else CacheError
            raise kind(run.stderr.decode('utf-8', errors='replace')[:4096] or 'native compiler failed')
        if len(run.stdout) > ARTIFACT_LIMIT + 1:
            raise CacheError('native compiler output byte limit')
        return run.stdout

    def pack(self, source):
        return self._run('pack', source, 1048576)

    def verify(self, artifact):
        raw = self._run('verify', artifact, ARTIFACT_LIMIT)
        try:
            result = json.loads(raw)
            if result['valid'] is not True or result['engine_adapter_ready'] is not False or result['game_tested'] is not False:
                raise ValueError('unexpected compiler status')
            for field in ('input_sha256', 'cache_key'):
                if not isinstance(result[field], str) or not re.fullmatch('[0-9a-f]{64}', result[field]):
                    raise ValueError('invalid compiler identity')
            return result
        except (ValueError, KeyError, TypeError) as error:
            raise CacheError('invalid native compiler receipt') from error


def _identity(path):
    return files.canonical_directory(path.parent) + '\\' + path.name.casefold()


def _publish(path, data, fault, prefix):
    try:
        with files.anchor(path.parent):
            temporary = path.parent / ('.' + uuid.uuid4().hex + '.tmp')
            with files.staged(temporary, data, fault, prefix) as staged:
                files.move(staged, path)
                fault(prefix + ':published')
    except OSError as error:
        raise CacheError('cannot publish compiler artifact') from error


def default_compiler():
    root = Path(__file__).resolve().parents[1]
    packaged = root / 'runtime/nf_compiler.exe'
    return packaged if packaged.is_file() else root / 'build/Release/nf_compiler.exe'


def build_cache(project, directory, output=None, compiler=None, *, _fault=lambda stage: None):
    project = files.absolute(project)
    source = files.read(project, 1048576)
    def unchanged():
        if files.read(project, 1048576) != source:
            raise CacheError('project changed during cache operation')
    return build_bytes(source, directory, output, compiler, _inputs=(project,), _check=unchanged, _fault=_fault)


def build_bytes(source, directory, output=None, compiler=None, *, _inputs=(), _check=lambda: None, _fault=lambda stage: None):
    if not isinstance(source, bytes) or len(source) > 1048576:
        raise CacheError('compiler project byte limit')
    directory = files.absolute(directory)
    inputs = tuple(files.absolute(path) for path in _inputs)
    output = files.absolute(output) if output is not None else None
    native = NativeCompiler(compiler if compiler is not None else default_compiler())
    input_hash = digest(source)
    key = digest(b'neonforge-compiler-cache-1\0' + bytes.fromhex(native.identity) + bytes.fromhex(input_hash))
    if output is not None and _identity(output) in tuple(_identity(path) for path in (*inputs, native.executable)):
        raise CacheError('compiler output cannot replace an input')
    with files.anchor(directory.parent):
        try:
            directory.mkdir()
        except FileExistsError:
            pass
        with files.anchor(directory):
            if any(files.is_within(path, directory) for path in (*inputs, native.executable)):
                raise CacheError('compiler inputs must be outside the cache directory')
            if output is not None and files.is_within(output, directory):
                raise CacheError('explicit output must be outside the cache directory')
            with files.exclusive(directory / '.lock'):
                if output is not None:
                    try:
                        native.verify(files.read(output, ARTIFACT_LIMIT))
                    except FileNotFoundError:
                        pass
                    except InvalidArtifact as error:
                        raise CacheError('existing output is not a valid compiler artifact') from error
                entry = directory / (key + '.nfc')
                hit = False
                try:
                    artifact = files.read(entry, ARTIFACT_LIMIT)
                    receipt = native.verify(artifact)
                    if receipt['input_sha256'] != input_hash:
                        raise InvalidArtifact('cached artifact input identity mismatch')
                    hit = True
                except (FileNotFoundError, InvalidArtifact):
                    artifact = native.pack(source)
                    receipt = native.verify(artifact)
                    if receipt['input_sha256'] != input_hash:
                        raise CacheError('compiler artifact does not match the input')
                _check()
                native.unchanged()
                if not hit:
                    _publish(entry, artifact, _fault, 'cache')
                if output is not None:
                    _publish(output, artifact, _fault, 'output')
                return {'cache_hit': hit, 'cache_key': key, 'ir_key': receipt['cache_key'],
                        'input_sha256': input_hash, 'compiler_sha256': native.identity,
                        'compiler_version': receipt['compiler_version'], 'engine_adapter_ready': False, 'game_tested': False}


def main():
    parser = argparse.ArgumentParser(description='Build validated offline compiler artifacts with a local cache.')
    commands = parser.add_subparsers(dest='command', required=True)
    build = commands.add_parser('build')
    build.add_argument('project')
    build.add_argument('cache')
    build.add_argument('--output')
    build.add_argument('--compiler')
    args = parser.parse_args()
    try:
        result = build_cache(args.project, args.cache, args.output, args.compiler)
        print(json.dumps(result, sort_keys=True, separators=(',', ':')))
        return 0
    except (CacheError, OSError, ValueError) as error:
        print(json.dumps({'error': str(error)[:4096]}), file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
