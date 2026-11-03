"""Compiler cache recovery through real native artifacts and Windows files."""
from pathlib import Path
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

SOURCE = Path(__file__).resolve().parents[1]
BUILD = Path(sys.argv[1]).resolve()
sys.argv = sys.argv[:1]
sys.path.insert(0, str(SOURCE / 'tools'))
import compiler_cache as cache


class CacheTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='nf-cache-', dir=BUILD)
        self.root = Path(self.temp.name)
        self.project = self.root / 'project.json'
        self.project.write_bytes((SOURCE / 'examples/compiler/original-project.json').read_bytes())
        self.compiler = BUILD / 'nf_compiler.exe'
        self.directory = self.root / 'cache'
        self.output = self.root / 'result.nfc'

    def tearDown(self):
        self.temp.cleanup()

    def build(self, **kwargs):
        return cache.build_cache(self.project, self.directory, self.output, self.compiler, **kwargs)

    def test_cache_hit_never_packs_and_survives_a_new_process(self):
        first = self.build()
        saved = self.output.read_bytes()
        self.assertFalse(first['cache_hit'])
        with patch.object(cache.NativeCompiler, 'pack', side_effect=AssertionError('cache hit compiled source')):
            second = self.build()
        self.assertTrue(second['cache_hit'])
        self.assertEqual(first['cache_key'], second['cache_key'])
        run = subprocess.run([sys.executable, str(SOURCE / 'tools/compiler_cache.py'), 'build', str(self.project), str(self.directory), '--output', str(self.output), '--compiler', str(self.compiler)], capture_output=True, timeout=30)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertTrue(json.loads(run.stdout)['cache_hit'])
        self.assertEqual(self.output.read_bytes(), saved)

    def test_corrupted_entry_is_rebuilt_and_input_changes_invalidate(self):
        first = self.build()
        entry = next(self.directory.glob('*.nfc'))
        original = entry.read_bytes()
        entry.write_bytes(b'{truncated')
        self.assertFalse(self.build()['cache_hit'])
        self.assertEqual(entry.read_bytes(), original)
        self.project.write_bytes(self.project.read_bytes() + b'\n')
        second = self.build()
        self.assertFalse(second['cache_hit'])
        self.assertNotEqual(first['cache_key'], second['cache_key'])
        self.assertEqual(first['ir_key'], second['ir_key'])

    def test_compiler_bytes_invalidate_even_with_the_same_version(self):
        self.build()
        other = self.root / 'compiler.exe'
        shutil.copy2(self.compiler, other)
        other.write_bytes(other.read_bytes() + b'\0')
        result = cache.build_cache(self.project, self.directory, self.output, other)
        self.assertFalse(result['cache_hit'])
        self.assertEqual(len(list(self.directory.glob('*.nfc'))), 2)

    def test_invalid_source_and_failed_writes_keep_last_valid_output(self):
        self.build()
        saved = self.output.read_bytes()
        self.project.write_text('{')
        with self.assertRaises(cache.CacheError): self.build()
        self.assertEqual(self.output.read_bytes(), saved)
        self.project.write_bytes((SOURCE / 'examples/compiler/original-project.json').read_bytes() + b' ')
        for stage in ('cache:half', 'cache:flushed', 'output:half', 'output:flushed'):
            def fail(point):
                if point == stage: raise OSError('injected write failure')
            with self.assertRaises(cache.CacheError): self.build(_fault=fail)
            self.assertEqual(self.output.read_bytes(), saved)
        self.assertTrue(cache.NativeCompiler(self.compiler).verify(saved)['valid'])

    def test_unrelated_files_and_input_paths_cannot_be_overwritten(self):
        self.output.write_bytes(b'unrelated')
        with self.assertRaises(cache.CacheError): self.build()
        self.assertEqual(self.output.read_bytes(), b'unrelated')
        original = self.project.read_bytes()
        with self.assertRaises(cache.CacheError): cache.build_cache(self.project, self.directory, self.project, self.compiler)
        self.assertEqual(self.project.read_bytes(), original)
        with self.assertRaises(cache.CacheError): cache.build_cache(self.project, self.directory, self.directory / 'other.nfc', self.compiler)

    def test_lock_and_linked_cache_paths_are_refused(self):
        self.build()
        with cache.files.exclusive(self.directory / '.lock'):
            with self.assertRaises(cache.CacheError): self.build()
        external = self.root / 'external'
        external.mkdir()
        sentinel = external / 'sentinel'
        sentinel.write_bytes(b'preserve')
        link = self.root / 'linked'
        run = subprocess.run(['cmd', '/d', '/c', 'mklink', '/J', str(link), str(external)], capture_output=True)
        self.assertEqual(run.returncode, 0, run.stderr)
        try:
            with self.assertRaises(cache.CacheError): cache.build_cache(self.project, link, None, self.compiler)
            self.assertEqual(sentinel.read_bytes(), b'preserve')
            self.assertEqual(list(external.iterdir()), [sentinel])
        finally:
            os.rmdir(link)

    def test_source_change_during_compilation_does_not_publish(self):
        original_pack = cache.NativeCompiler.pack
        def changed(native, data):
            self.project.write_bytes(data + b' ')
            return original_pack(native, data)
        with patch.object(cache.NativeCompiler, 'pack', changed):
            with self.assertRaises(cache.CacheError): self.build()
        self.assertFalse(self.output.exists())
        self.assertEqual(list(self.directory.glob('*.nfc')), [])

    def test_hard_linked_entry_is_never_replaced(self):
        self.build()
        entry = next(self.directory.glob('*.nfc'))
        external = self.root / 'external.nfc'
        os.link(entry, external)
        saved = external.read_bytes()
        with self.assertRaises(cache.CacheError): self.build()
        self.assertEqual(entry.read_bytes(), saved)
        self.assertEqual(external.read_bytes(), saved)

    def test_interruption_after_output_publication_leaves_a_valid_result(self):
        self.build()
        self.project.write_bytes(self.project.read_bytes() + b'\n')
        code = 'import os,sys;sys.path.insert(0,sys.argv[1]);import compiler_cache as c;c.build_cache(sys.argv[2],sys.argv[3],sys.argv[4],sys.argv[5],_fault=lambda s:os._exit(17) if s=="output:published" else None)'
        run = subprocess.run([sys.executable, '-c', code, str(SOURCE / 'tools'), str(self.project), str(self.directory), str(self.output), str(self.compiler)], capture_output=True, timeout=30)
        self.assertEqual(run.returncode, 17, run.stderr)
        receipt = cache.NativeCompiler(self.compiler).verify(self.output.read_bytes())
        self.assertEqual(receipt['input_sha256'], cache.digest(self.project.read_bytes()))
        self.assertTrue(self.build()['cache_hit'])

    def test_process_interruption_keeps_old_output_and_next_run_recovers(self):
        self.build()
        saved = self.output.read_bytes()
        self.project.write_bytes(self.project.read_bytes() + b'\n')
        for stage in ('cache:half', 'cache:flushed', 'cache:published', 'output:half', 'output:flushed'):
            code = 'import os,sys;sys.path.insert(0,sys.argv[1]);import compiler_cache as c;c.build_cache(sys.argv[2],sys.argv[3],sys.argv[4],sys.argv[5],_fault=lambda s:os._exit(17) if s==sys.argv[6] else None)'
            run = subprocess.run([sys.executable, '-c', code, str(SOURCE / 'tools'), str(self.project), str(self.directory), str(self.output), str(self.compiler), stage], capture_output=True, timeout=30)
            self.assertEqual(run.returncode, 17, run.stderr)
            self.assertEqual(self.output.read_bytes(), saved)
            self.build()
            saved = self.output.read_bytes()
            self.project.write_bytes(self.project.read_bytes() + b' ')


if __name__ == '__main__': unittest.main()
