"""Actual native console, command stream and self-contained preview checks."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

BUILD = Path(sys.argv[1]).resolve()
sys.argv = sys.argv[:1]


class ConsoleCliTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.project = self.root / 'original.json'
        self.project.write_text(json.dumps({'format': 1, 'title': 'Original console', 'settings': [
            {'id': 'example.count', 'label': 'Count', 'type': 'integer', 'default': 2, 'min': 1, 'max': 8}]}))

    def run_console(self, mode, data=b'', path=None):
        return subprocess.run([str(BUILD / 'nf_console.exe'), mode, str(path or self.project)],
                              input=data, capture_output=True, cwd=self.root, timeout=20)

    def test_check_and_stream_continue_after_invalid_command(self):
        self.assertEqual(self.run_console('check').returncode, 0)
        commands = b'{"op":"set","id":"example.count","value":4}\n{"op":"set","id":"example.count","value":99}\n{"op":"get","id":"example.count"}\n'
        result = self.run_console('run', commands)
        self.assertEqual(result.returncode, 1, result.stderr)
        lines = [json.loads(line) for line in result.stdout.splitlines()]
        self.assertEqual([line['ok'] for line in lines], [True, False, True])
        self.assertEqual(lines[2]['result'], 4)
        self.assertNotIn(str(self.root).encode(), result.stdout + result.stderr)

    def test_snapshots_restore_and_input_rebind_survive_new_process(self):
        result = self.run_console('run', b'{"op":"bind","id":"core.menu","chord":"Ctrl+F10"}\n{"op":"snapshot"}\n')
        self.assertEqual(result.returncode, 0)
        snapshot = json.loads(result.stdout.splitlines()[-1])['result']
        commands = [dict(op='restore', snapshot=snapshot), dict(op='key', code='F10', pressed=True, modifiers=['Ctrl'])]
        result = self.run_console('run', b'\n'.join(json.dumps(c).encode() for c in commands))
        self.assertEqual(result.returncode, 0)
        self.assertTrue(json.loads(result.stdout.splitlines()[-1])['result']['menu_open'])

    def test_limits_duplicate_keys_and_generic_errors(self):
        for payload in (b'x' * 16385 + b'\n', b'{"op":"list","op":"snapshot"}\n', b'\xff\n'):
            result = self.run_console('run', payload + b'{"op":"snapshot"}\n')
            self.assertEqual(result.returncode, 1)
            lines = [json.loads(line) for line in result.stdout.splitlines()]
            self.assertFalse(lines[0]['ok'])
            self.assertTrue(lines[1]['ok'])
        self.project.write_text('{"format":1,"format":1}')
        self.assertNotEqual(self.run_console('check').returncode, 0)
        self.project.write_bytes(b' ' * (1048576 + 1))
        self.assertNotEqual(self.run_console('check').returncode, 0)

    def test_preview_embedded_labels_cannot_close_script_or_load_network_assets(self):
        self.project.write_text(json.dumps({'format': 1, 'title': '</script><img src=x onerror=alert(1)>'}))
        before = hashlib.sha256(self.project.read_bytes()).hexdigest()
        result = self.run_console('preview')
        self.assertEqual(result.returncode, 0, result.stderr)
        html = result.stdout.decode('utf-8')
        self.assertIn("connect-src 'none'", html)
        self.assertIn('Content-Security-Policy', html)
        self.assertIn('\\u003c/script\\u003e', html)
        self.assertNotIn('</script><img', html)
        self.assertNotIn('innerHTML', html)
        self.assertNotIn('localStorage', html)
        self.assertNotIn('fetch(', html)
        self.assertEqual(hashlib.sha256(self.project.read_bytes()).hexdigest(), before)


if __name__ == '__main__':
    unittest.main()
