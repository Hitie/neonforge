"""Static metadata checks using original SDK files and an original export fixture."""
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

BUILD = Path(sys.argv[1]).resolve()
sys.argv = sys.argv[:1]


class ImageTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='nf-image-')
        self.root = Path(self.temp.name)
        self.image = self.root / 'original.dll'
        shutil.copy2(BUILD / 'NeonForge.Core.dll', self.image)

    def tearDown(self):
        self.temp.cleanup()

    def run_image(self, *args, code=0):
        run = subprocess.run([str(BUILD / 'nf_image.exe'), *map(str, args)],
                             capture_output=True, timeout=20)
        self.assertEqual(run.returncode, code, run.stdout + run.stderr)
        self.assertEqual(run.stderr, b'')
        report = json.loads(run.stdout)
        for key in ('activation_authorized', 'engine_adapter_ready', 'game_tested'):
            self.assertIs(report[key], False)
        self.assertNotIn(str(self.root).lower(), run.stdout.decode().lower())
        self.assertNotIn(str(BUILD).lower(), run.stdout.decode().lower())
        return report

    def test_original_core_hash_and_loader_export_agree(self):
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        kernel.LoadLibraryExW.argtypes = [wintypes.LPCWSTR, wintypes.HANDLE, wintypes.DWORD]
        kernel.LoadLibraryExW.restype = wintypes.HMODULE
        kernel.GetProcAddress.argtypes = [wintypes.HMODULE, ctypes.c_char_p]
        kernel.GetProcAddress.restype = ctypes.c_void_p
        kernel.FreeLibrary.argtypes = [wintypes.HMODULE]
        kernel.FreeLibrary.restype = wintypes.BOOL
        module = kernel.LoadLibraryExW(str(self.image), None, 0x1100)
        self.assertTrue(module)
        try:
            for name in ('nf_get_api', 'nf_get_jobs_api', 'nf_get_typed_api'):
                report = self.run_image('inspect', self.image, '--symbol', name)
                address = kernel.GetProcAddress(module, name.encode('ascii'))
                self.assertTrue(address)
                self.assertEqual(int(report['rva']), address - module)
                self.assertEqual(report['span']['kind'], 'code')
                self.assertFalse(report['span']['writable'])
                self.assertFalse(report['forwarded'])
                self.assertEqual(report['file_sha256'], hashlib.sha256(self.image.read_bytes()).hexdigest())
                checked = self.run_image('span', self.image, report['rva'], '1', '--code')
                self.assertEqual(checked['span'], report['span'])
        finally:
            self.assertTrue(kernel.FreeLibrary(module))

    def test_forwarder_is_reported_without_target_or_live_address(self):
        report = self.run_image('inspect', BUILD / 'nf_image_fixture.dll', '--symbol', 'nf_forwarded')
        self.assertTrue(report['forwarded'])
        self.assertEqual(report['ordinal'], '8')
        self.assertNotIn('span', report)
        text = json.dumps(report)
        for omitted in ('KERNEL32', 'GetCurrentProcessId', 'nf_forwarded', 'image_base', 'timestamp', 'address'):
            self.assertNotIn(omitted, text)

    def test_ordinal_only_and_exact_case(self):
        image = BUILD / 'nf_image_fixture.dll'
        report = self.run_image('inspect', image, '--ordinal', '9')
        self.assertTrue(report['found'])
        self.assertFalse(report['forwarded'])
        self.assertEqual(report['named_exports'], '2')
        for option, value in [('--symbol', 'NF_direct'), ('--symbol', 'nf_ordinal'), ('--ordinal', '6')]:
            self.assertFalse(self.run_image('inspect', image, option, value, code=2)['found'])

    def test_summary_and_errors_omit_untrusted_strings(self):
        data = bytearray(self.image.read_bytes())
        data[2:40] = b'PRIVATE-EXAMPLE-MARKER'.ljust(38, b'!')
        self.image.write_bytes(data)
        report = self.run_image('inspect', self.image)
        self.assertNotIn('PRIVATE-EXAMPLE-MARKER', json.dumps(report))
        self.image.write_bytes(b'PRIVATE-EXAMPLE-MARKER')
        report = self.run_image('inspect', self.image, code=1)
        self.assertEqual(set(report), {'format', 'error', 'activation_authorized', 'engine_adapter_ready', 'game_tested'})
        self.assertNotIn('PRIVATE-EXAMPLE-MARKER', json.dumps(report))

    def test_invalid_arguments_are_refused_before_file_observation(self):
        missing = self.root / 'missing.dll'
        for args in [[], ['other', missing], ['inspect', missing, '--unknown', 'x'],
                     ['inspect', missing, '--ordinal', '-1'], ['inspect', missing, '--ordinal', '01'],
                     ['inspect', missing, '--symbol', 'x' * 513], ['span', missing, '0', '0'],
                     ['span', missing, '4294967296', '1'], ['span', missing, '1', '1', '--unknown']]:
            with self.subTest(args=args):
                self.assertEqual(self.run_image(*args, code=1)['error'], 'image_arguments')

    def test_headers_and_unmapped_ranges_are_not_code(self):
        report = self.run_image('span', self.image, '32', '8')
        self.assertEqual(report['span']['kind'], 'headers')
        self.assertEqual(report['span']['file_offset'], '32')
        self.assertEqual(self.run_image('span', self.image, '32', '8', '--code', code=1)['error'],
                         'image_not_immutable_code')
        self.run_image('span', self.image, '4294967295', '2', code=1)

    def test_hardlinked_file_is_refused(self):
        linked = self.root / 'linked.dll'
        os.link(self.image, linked)
        self.assertEqual(self.run_image('inspect', self.image, code=1)['error'], 'image_file_identity')

    def test_directory_junction_is_refused(self):
        link = self.root / 'junction'
        target = self.root / 'real'
        target.mkdir()
        shutil.copy2(self.image, target / 'original.dll')
        made = subprocess.run(['cmd', '/c', 'mklink', '/J', str(link), str(target)], capture_output=True)
        self.assertEqual(made.returncode, 0, made.stdout + made.stderr)
        try:
            self.assertEqual(self.run_image('inspect', link / 'original.dll', code=1)['error'], 'image_file_identity')
        finally:
            os.rmdir(link)

    def test_path_traversal_alternate_streams_and_devices_are_refused(self):
        for path in (str(self.root) + '\\..\\original.dll', str(self.image) + ':stream',
                     '\\\\?\\' + str(self.image), 'NUL', str(self.image) + '.'):
            with self.subTest(path=path):
                self.run_image('inspect', path, code=1)

    def test_reserved_device_components_are_refused_before_open(self):
        for name in ('NUL', 'CON.dll', 'com1', 'LPT9.txt', 'AUX', 'PRN', 'nul .dll', 'COM\u00b9', 'LPT\u00b3', 'CONIN$'):
            with self.subTest(name=name):
                self.assertEqual(self.run_image('inspect', self.root / name, code=1)['error'], 'image_file_path')

    def test_open_writer_is_refused_without_changing_bytes(self):
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        kernel.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                      ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
        kernel.CreateFileW.restype = wintypes.HANDLE
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        kernel.CloseHandle.restype = wintypes.BOOL
        before = self.image.read_bytes()
        handle = kernel.CreateFileW(str(self.image), 0x40000000, 3, None, 3, 0, None)
        self.assertNotEqual(handle, ctypes.c_void_p(-1).value)
        try:
            self.assertEqual(self.run_image('inspect', self.image, code=1)['error'], 'image_file_open_refused')
        finally:
            self.assertTrue(kernel.CloseHandle(handle))
        self.assertEqual(self.image.read_bytes(), before)


if __name__ == '__main__':
    unittest.main()
