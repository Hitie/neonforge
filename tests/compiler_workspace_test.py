"""Real file-based source builds and deterministic settled watching."""
from pathlib import Path
import json
import os
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

SOURCE = Path(__file__).resolve().parents[1]
BUILD = Path(sys.argv[1]).resolve()
sys.argv = sys.argv[:1]
sys.path.insert(0, str(SOURCE / 'tools'))
import compiler_workspace as workspace
import compiler_cache as cache


class WorkspaceTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='nf-workspace-', dir=BUILD)
        self.root = Path(self.temp.name)
        self.manifest = self.root / 'workspace.json'
        self.main = self.root / 'main.nfs'
        self.math = self.root / 'math.nfs'
        self.main.write_text('module demo.main; import demo.math as math; fn answer()->i64{return math.twice(21);}', encoding='utf-8')
        self.math.write_text('module demo.math; fn twice(x:i64)->i64{return x*2;}', encoding='utf-8')
        self.manifest.write_text(json.dumps({'format': 1, 'files': ['math.nfs', 'main.nfs']}))
        self.directory = self.root / 'cache'
        self.output = self.root / 'result.nfc'
        self.compiler = BUILD / 'nf_compiler.exe'

    def tearDown(self): self.temp.cleanup()

    def build(self):
        return workspace.build_workspace(self.manifest, self.directory, self.output, self.compiler)

    def watcher(self):
        return workspace.Watcher(self.manifest, self.directory, self.output, self.compiler, settle=.1)

    def test_real_files_build_and_manifest_reordering_hits_cache(self):
        originals = [p.read_bytes() for p in (self.main, self.math)]
        first = self.build()
        self.assertFalse(first['cache_hit'])
        self.manifest.write_text('{"format":1,"files":["main.nfs","math.nfs"]}')
        second = self.build()
        self.assertTrue(second['cache_hit'])
        self.assertEqual(first['ir_key'], second['ir_key'])
        self.assertEqual([p.read_bytes() for p in (self.main, self.math)], originals)
        artifact = json.loads(self.output.read_bytes())
        self.assertEqual([f['path'] for f in json.loads(artifact['source_json'])['files']], ['main.nfs', 'math.nfs'])

    def test_invalid_sources_keep_output_and_report_virtual_byte_spans(self):
        self.build()
        saved = self.output.read_bytes()
        self.main.write_bytes('module demo.main; // 夜\r\nfn answer()->i64{return true;}'.encode())
        with self.assertRaises(workspace.WorkspaceError) as caught: self.build()
        diagnostic = caught.exception.diagnostic
        self.assertEqual(diagnostic['code'], 'type')
        self.assertEqual(diagnostic['span']['file'], 'main.nfs')
        self.assertEqual(diagnostic['span']['line'], '2')
        self.assertNotIn(str(self.root), json.dumps(diagnostic))
        self.assertEqual(self.output.read_bytes(), saved)

    def test_manifest_schema_limits_and_unsafe_paths(self):
        for value in (
            {'format': True, 'files': ['main.nfs']}, {'format': 1, 'files': []},
            {'format': 1, 'files': ['main.nfs', 'main.nfs']},
            {'format': 1, 'files': ['../main.nfs']}, {'format': 1, 'files': ['MAIN.nfs']},
            {'format': 1, 'files': ['con.nfs']}, {'format': 1, 'files': ['a\\main.nfs']},
            {'format': 1, 'files': ['main.nfs'], 'unexpected': True},
            {'format': 1, 'files': ['main.nfs'] * 65},
        ):
            self.manifest.write_text(json.dumps(value))
            with self.assertRaises(workspace.WorkspaceError): workspace.read_workspace(self.manifest)
        for raw in (b'{"format":1,"format":1,"files":["main.nfs"]}', b' '*65537,
                    b'{"format":1.000000000000000000000000000001,"files":["main.nfs"]}',
                    b'{"format":1e9999999999999999999999999999999,"files":["main.nfs"]}'):
            self.manifest.write_bytes(raw)
            with self.assertRaises(workspace.WorkspaceError): workspace.read_workspace(self.manifest)
        self.assertFalse(self.output.exists())

    def test_input_changes_during_pack_reject_publication(self):
        original = cache.NativeCompiler.pack
        def changed(native, source):
            self.math.write_bytes(self.math.read_bytes() + b' ')
            return original(native, source)
        with patch.object(cache.NativeCompiler, 'pack', changed):
            with self.assertRaises(workspace.WorkspaceError): self.build()
        self.assertFalse(self.output.exists())
        self.assertEqual(list(self.directory.glob('*.nfc')), [])

    def test_output_cannot_replace_manifest_or_source(self):
        for target in (self.main, self.manifest):
            saved = target.read_bytes()
            with self.assertRaises(workspace.WorkspaceError):
                workspace.build_workspace(self.manifest, self.directory, target, self.compiler)
            self.assertEqual(target.read_bytes(), saved)

    def test_watcher_settles_is_quiet_and_recovers_after_errors(self):
        watcher = self.watcher()
        self.assertIsNone(watcher.poll(0))
        self.assertIsNone(watcher.poll(.05))
        event = watcher.poll(.2)
        self.assertEqual(event['status'], 'built')
        self.assertIsNone(watcher.poll(.4))
        saved = self.output.read_bytes()
        self.main.write_text('module demo.main; fn broken()->i64{return false;}')
        self.assertIsNone(watcher.poll(.5))
        error = watcher.poll(.7)
        self.assertEqual(error['status'], 'error')
        self.assertEqual(error['diagnostic']['code'], 'type')
        self.assertEqual(self.output.read_bytes(), saved)
        self.assertIsNone(watcher.poll(.9))
        self.main.write_text('module demo.main; fn answer()->i64{return 43;}')
        self.assertIsNone(watcher.poll(1))
        self.assertEqual(watcher.poll(1.2)['status'], 'built')
        self.assertNotEqual(self.output.read_bytes(), saved)

    def test_missing_input_errors_are_deduplicated_then_recover(self):
        self.main.unlink()
        watcher = self.watcher()
        error = watcher.poll(0)
        self.assertEqual(error['status'], 'error')
        self.assertNotIn(str(self.root), json.dumps(error))
        self.assertIsNone(watcher.poll(.1))
        self.main.write_text('module demo.main; fn answer()->i64{return 42;}')
        self.assertIsNone(watcher.poll(.2))
        self.assertEqual(watcher.poll(.4)['status'], 'built')

    def test_linked_source_is_rejected_without_touching_target(self):
        external = self.root / 'external.nfs'
        os.link(self.main, external)
        saved = external.read_bytes()
        with self.assertRaises(workspace.WorkspaceError): self.build()
        self.assertEqual(external.read_bytes(), saved)

    def test_cli_build_and_bounded_watch(self):
        base = [sys.executable, str(SOURCE / 'tools/compiler_workspace.py')]
        args = [str(self.manifest), str(self.directory), '--output', str(self.output), '--compiler', str(self.compiler)]
        built = subprocess.run(base + ['build'] + args, capture_output=True, timeout=30)
        self.assertEqual(built.returncode, 0, built.stderr)
        self.assertEqual(json.loads(built.stdout)['status'], 'built')
        watched = subprocess.run(base + ['watch'] + args + ['--poll-ms', '10', '--settle-ms', '10', '--iterations', '4'], capture_output=True, timeout=30)
        self.assertEqual(watched.returncode, 0, watched.stderr)
        events = [json.loads(line) for line in watched.stdout.splitlines()]
        self.assertEqual(len(events), 1)
        self.assertTrue(events[0]['cache_hit'])

    def test_watcher_retries_locked_cache_after_a_delay(self):
        self.build()
        saved = self.output.read_bytes()
        watcher = self.watcher()
        self.assertIsNone(watcher.poll(0))
        with cache.files.exclusive(self.directory / '.lock'):
            error = watcher.poll(.2)
        self.assertEqual(error['status'], 'error')
        self.assertEqual(self.output.read_bytes(), saved)
        self.assertIsNone(watcher.poll(.4))
        self.assertEqual(watcher.poll(1.3)['status'], 'built')

    def test_manifest_change_during_build_and_source_size_limits(self):
        snapshot = workspace.read_workspace(self.manifest)
        self.manifest.write_bytes(self.manifest.read_bytes() + b' ')
        with self.assertRaises(workspace.WorkspaceError):
            workspace.build_snapshot(snapshot, self.directory, self.output, self.compiler)
        self.assertFalse(self.output.exists())
        self.main.write_bytes(b' ' * 600000)
        self.math.write_bytes(b' ' * 600000)
        with self.assertRaises(workspace.WorkspaceError): workspace.read_workspace(self.manifest)

    def test_missing_source_recovery_clears_a_previous_diagnostic(self):
        watcher = self.watcher()
        watcher.poll(0)
        self.assertEqual(watcher.poll(.2)['status'], 'built')
        original = self.main.read_bytes()
        self.main.unlink()
        self.assertEqual(watcher.poll(.4)['status'], 'error')
        self.main.write_bytes(original)
        self.assertIsNone(watcher.poll(.6))
        self.assertEqual(watcher.poll(.8)['status'], 'built')


if __name__ == '__main__': unittest.main()
