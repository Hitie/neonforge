"""Exercise original-process identity, lifecycle and recovery boundaries."""
import ctypes as c
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import window_smoke as smoke
from window_smoke import Fixture, Config, Control, k, u, wait_for
BUILD = smoke.BUILD
class WindowContractTests(unittest.TestCase):
    def test_missing_api_function_is_rejected_before_entry(self):
        with Fixture(core=BUILD / 'nf_window_partial_core.dll') as f:
            f.request(1)
            f.stopped(-1)
            self.assertEqual(f.control.error, 4)
            self.assertIsNone(f.child.poll())

    def test_optimized_cli_reports_only_work_and_cleanup(self):
        result = subprocess.run([sys.executable, '-O', str(Path(smoke.__file__)), '--runtime', str(BUILD), '--cycles', '3'],
                                capture_output=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(set(report), {'format', 'kind', 'cycles', 'same_owner_thread', 'core_version', 'answer',
                                       'callbacks_per_cycle', 'core_cleanup_verified', 'bootstrap_resident_until_exit', 'game_tested'})
        self.assertEqual((report['cycles'], report['answer'], report['callbacks_per_cycle']), (3, 42, 8))
        self.assertTrue(report['core_cleanup_verified'])
        self.assertTrue(report['bootstrap_resident_until_exit'])
        self.assertFalse(report['game_tested'])
        for count in ['0', '101', '-1']:
            refused = subprocess.run([sys.executable, str(Path(smoke.__file__)), '--runtime', str(BUILD), '--cycles', count],
                                     capture_output=True, timeout=10)
            self.assertNotEqual(refused.returncode, 0)
            self.assertEqual(refused.stdout, b'')

    def test_controller_rejects_window_and_thread_from_another_target(self):
        with Fixture() as f:
            for field in ['pid', 'tid', 'window']:
                info = dict(f.info)
                info[field] += 1
                with self.subTest(field=field), self.assertRaises(smoke.SmokeError):
                    smoke.validate_target(info, f.child, f.build)
            for info in [[], {}, {**f.info, 'tid': 'bad'}, {**f.info, 'window': -1}, {**f.info, 'pid': 1 << 32}]:
                with self.subTest(info=info), self.assertRaises(smoke.SmokeError):
                    smoke.validate_target(info, f.child, f.build)

    def test_completed_request_cannot_be_replayed(self):
        with Fixture() as f:
            f.request(1)
            ctl = f.control
            ctl.command, ctl.pending = 2, 1
            assert u.PostThreadMessageW(f.info['tid'], f.message, ctl.config.cookie, ctl.request_id)
            time.sleep(.15)
            self.assertEqual((ctl.pending, ctl.callbacks), (1, 0))
            ctl.request_id += 1
            assert u.PostThreadMessageW(f.info['tid'], f.message, ctl.config.cookie, ctl.request_id)
            wait_for(lambda: not ctl.pending)
            self.assertEqual(ctl.callbacks, 1)
            f.request(3)
            f.stopped()

    def test_owner_thread_work_and_clean_stop(self):
        with Fixture() as f:
            f.request(1)
            self.assertEqual((f.control.state, f.control.error, f.control.answer), (1, 0, 42))
            self.assertEqual(f.control.owner_tid, f.info['tid'])
            self.assertEqual(f.control.bootstrap_resident, 1)
            for _ in range(8): f.request(2)
            self.assertEqual(f.control.callbacks, 8)
            f.request(3)
            f.stopped()
    def test_image_hash_rejection_cleans_up(self):
        with Fixture() as f:
            f.control.config.image_hash[0] ^= 1
            f.request(1)
            f.stopped(-1)
            self.assertEqual(f.control.error, 2)
            self.assertFalse((f.scratch / 'data').exists())
    def test_core_hash_rejection_cleans_up(self):
        with Fixture() as f:
            f.control.config.core_hash[0] ^= 1
            f.request(1)
            f.stopped(-1)
            self.assertEqual(f.control.error, 3)
    def test_identity_fields_rejected(self):
        for field in ['image_path', 'window', 'controller_started', 'reserved']:
            with self.subTest(field=field), Fixture() as f:
                cfg = f.control.config
                if field == 'image_path': cfg.image_path = str(f.scratch / 'nf_window_host.exe')
                else: setattr(cfg, field, getattr(cfg, field) + 1)
                f.request(1)
                f.stopped(-1)
                self.assertNotEqual(f.control.error, 0)
    def test_repeat_sessions_release_mapping(self):
        with Fixture() as f:
            for _ in range(12):
                f.request(1)
                self.assertEqual(f.control.state, 1)
                f.request(2)
                self.assertEqual(f.control.callbacks, 1)
                f.request(3)
                f.stopped()
                f.close_mapping()
                f.open_mapping()
    def test_stale_cookie_and_sequence_ignore_request(self):
        with Fixture() as f:
            f.request(1, cookie=f.control.config.cookie ^ 1, wait=False)
            time.sleep(.15)
            self.assertEqual((f.control.pending, f.control.state), (1, 0))
            assert u.PostThreadMessageW(f.info['tid'], f.message, f.control.config.cookie, f.control.request_id - 1)
            time.sleep(.15)
            self.assertEqual((f.control.pending, f.control.state), (1, 0))
            assert u.PostThreadMessageW(f.info['tid'], f.message, f.control.config.cookie, f.control.request_id)
            wait_for(lambda: not f.control.pending)
            self.assertEqual(f.control.state, 1)
            f.request(3)
            f.stopped()
    def test_unknown_and_repeat_start_preserve_live_runtime(self):
        with Fixture() as f:
            f.request(1)
            for command in [99, 1]:
                f.request(command)
                self.assertEqual(f.control.state, 1)
                self.assertNotEqual(f.control.error, 0)
            f.request(2)
            self.assertEqual(f.control.callbacks, 1)
            f.request(3)
            f.stopped()
    def test_configuration_change_stops_using_original_snapshot(self):
        with Fixture() as f:
            f.request(1)
            f.control.config.data_root = str(f.scratch / 'changed')
            f.request(2)
            f.stopped(-1)
            self.assertFalse((f.scratch / 'changed').exists())

    def test_ignored_cookie_does_not_retain_mapping(self):
        with Fixture() as f:
            f.request(1, cookie=f.control.config.cookie ^ 1, wait=False)
            time.sleep(.15)
            f.close_mapping()
            f.open_mapping()
            f.request(1)
            self.assertEqual(f.control.state, 1)
            f.request(3)
            f.stopped()

    def test_invalid_mapping_can_be_replaced(self):
        for malformed in ['short', 'magic', 'version', 'size', 'pid', 'tid']:
            with self.subTest(malformed=malformed), Fixture() as f:
                if malformed == 'short':
                    f.close_mapping()
                    f.open_mapping(length=32)
                    cookie, sequence = 1, 1
                else:
                    setattr(f.control.config, malformed, getattr(f.control.config, malformed) + 1)
                    cookie, sequence = f.control.config.cookie, 1
                assert u.PostThreadMessageW(f.info['tid'], f.message, cookie, sequence)
                time.sleep(.06)
                self.assertIsNone(f.child.poll())
                f.close_mapping()
                f.open_mapping()
                f.request(1)
                self.assertEqual(f.control.state, 1)
                f.request(3)
                f.stopped()

    def test_ordinary_window_message_is_delivered(self):
        with Fixture() as f:
            f.request(1)
            self.assertEqual(f.control.owned, 2)  # one context and one registered function
            for message in [0x8000 + 10, f.message]:
                previous = u.SendMessageW(f.info['window'], 0x8000 + 11, 0, 0)
                assert u.PostMessageW(f.info['window'], message, 0x12345678, 0x23456789)
                wait_for(lambda: u.SendMessageW(f.info['window'], 0x8000 + 11, 0, 0) == previous + 1)
            self.assertEqual(u.SendMessageW(f.info['window'], 0x8000 + 12, 0, 0), 3)
            f.request(3)
            f.stopped()
            self.assertEqual(u.SendMessageW(f.info['window'], 0x8000 + 12, 0, 0), 2)

    def test_controller_process_loss_cleans_core(self):
        with tempfile.TemporaryDirectory(prefix='window-owner-', dir=None) as folder:
            record = Path(folder) / 'attached.json'
            worker = subprocess.Popen([__import__('sys').executable, __file__, '--owner-worker', str(record), str(BUILD)],
                                      creationflags=subprocess.CREATE_NO_WINDOW)
            mapping = view = 0
            info = None
            try:
                wait_for(lambda: record.exists() and record.stat().st_size > 0)
                info = json.loads(record.read_text())
                mapping = k.OpenFileMappingW(0xf001f, False, 'Local\\NeonForge.WindowBridge.' + str(info['pid']))
                self.assertTrue(mapping)
                view = k.MapViewOfFile(mapping, 0xf001f, 0, 0, c.sizeof(Control))
                self.assertTrue(view)
                ctl = Control.from_address(view)
                self.assertEqual(ctl.config.controller_pid, worker.pid)
                self.assertEqual(ctl.state, 1)
                worker.terminate()  # only the controller created by this test
                worker.wait(timeout=5)
                wait_for(lambda: ctl.state == 4)
                self.assertEqual((ctl.core_loaded, ctl.runtime_alive, ctl.owned), (0, 0, 0))
                self.assertEqual(u.SendMessageW(info['window'], 0x8000 + 12, 0, 0), 2)
                k.UnmapViewOfFile(view)
                k.CloseHandle(mapping)
                view = mapping = 0
                handle = k.OpenFileMappingW(0xf001f, False, 'Local\\NeonForge.WindowBridge.' + str(info['pid']))
                if handle: k.CloseHandle(handle)
                self.assertFalse(handle, 'target retained the old mapping')
            finally:
                if view: k.UnmapViewOfFile(view)
                if mapping: k.CloseHandle(mapping)
                if worker.poll() is None: worker.terminate(); worker.wait(timeout=5)
                if info:
                    u.PostMessageW(info['window'], 0x10, 0, 0)
                    wait_for(lambda: not u.SendMessageW(info['window'], 0x8000 + 12, 0, 0))
                # Worker was deliberately terminated, so its own private scratch remains.
                if info:
                    leftover = Path(info['scratch']).resolve()
                    assert leftover.is_relative_to(Path(folder).resolve())
                    shutil.rmtree(leftover)

    def test_incompatible_core_rolls_back(self):
        with Fixture(core=BUILD / 'nf_window_bad_core.dll') as f:
            f.request(1)
            f.stopped(-1)
            self.assertEqual(f.control.error, 4)
            self.assertEqual(u.SendMessageW(f.info['window'], 0x8000 + 12, 0, 0), 2)

    def test_context_failure_rolls_back_created_runtime(self):
        with Fixture(core=BUILD / 'nf_window_failing_core.dll') as f:
            f.request(1)
            f.stopped(-1)
            self.assertEqual(f.control.error, 5)
            self.assertEqual(u.SendMessageW(f.info['window'], 0x8000 + 12, 0, 0), 2)

    def test_failed_cleanup_retains_core_until_retry(self):
        with Fixture(core=BUILD / 'nf_window_retained_core.dll') as f:
            f.request(1)
            self.assertEqual((f.control.state, f.control.error), (-2, 5))
            self.assertEqual((f.control.core_loaded, f.control.runtime_alive), (1, 1))
            self.assertEqual(u.SendMessageW(f.info['window'], 0x8000 + 12, 0, 0), 3)
            f.request(2)
            self.assertEqual(f.control.state, -2)
            self.assertEqual((f.control.core_loaded, f.control.runtime_alive), (1, 1))
            f.request(3)
            f.stopped()
            self.assertEqual(u.SendMessageW(f.info['window'], 0x8000 + 12, 0, 0), 2)

    def test_nonterminated_paths_do_not_create_runtime(self):
        for field in ['image_path', 'data_root']:
            with self.subTest(field=field), Fixture() as f:
                # Write all 1024 UTF-16 units without an implicit ctypes terminator.
                address = c.addressof(f.control.config) + getattr(Config, field).offset
                c.memset(address, 0x41, 2048)
                f.request(1)
                f.stopped(-1)
                self.assertEqual(f.control.error, 1)

    def test_streamed_image_hash_and_file_rejections(self):
        with tempfile.TemporaryDirectory(prefix='window-hash-', dir=None) as folder:
            scratch = Path(folder)
            image = scratch / 'original.exe'
            shutil.copy2(BUILD / 'nf_window_host.exe', image)
            with image.open('ab') as stream:
                for _ in range(67): stream.write(b'\x35' * 1024 * 1024)
            with image.open('rb') as stream:
                digest = hashlib.file_digest(stream, 'sha256').hexdigest()
            def check(path, expected, code):
                result = subprocess.run([str(BUILD / 'nf_window_identity.exe'), str(path), expected], timeout=30)
                self.assertEqual(result.returncode, code)
            check(image, digest, 0)  # exceeds both the old 16 MiB ceiling and the game image size
            check(image, '0' * 64, 2)
            linked = scratch / 'linked.exe'
            __import__('os').link(image, linked)
            check(image, digest, 2)
            linked.unlink()
            check(image, digest, 0)
            with image.open('ab') as stream: stream.truncate(512 * 1024 * 1024 + 1)
            check(image, digest, 2)
            invalid = scratch / 'invalid.exe'
            invalid.write_bytes(b'Not an executable')
            check(invalid, hashlib.sha256(invalid.read_bytes()).hexdigest(), 2)
            check(scratch, '0' * 64, 2)

if __name__ == '__main__':
    import sys
    if len(sys.argv) == 4 and sys.argv[1] == '--owner-worker':
        smoke.BUILD = Path(sys.argv[3]).resolve()
        fixture = Fixture(scratch_parent=Path(sys.argv[2]).parent).__enter__()
        fixture.request(1)
        assert fixture.control.state == 1
        Path(sys.argv[2]).write_text(json.dumps({**fixture.info, 'scratch': str(fixture.scratch)}))
        while True: time.sleep(.05)
    else:
        smoke.BUILD = Path(sys.argv[1]).resolve()
        BUILD = smoke.BUILD
        sys.argv = [sys.argv[0], *sys.argv[2:]]
        unittest.main()
