"""Local release receipt binding, privacy, archive verification and publication."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import release_sdk as release

BUILD=Path(sys.argv[1]).resolve();sys.argv=sys.argv[:1]
SOURCE=Path(__file__).resolve().parents[1]


class ReleaseTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='nf-rel-',dir=BUILD)
        self.addCleanup(self.temp.cleanup);self.root=Path(self.temp.name)
        self.evidence=self.root/'evidence';self.evidence.mkdir()
        native=subprocess.run([str(BUILD/'nf_benchmark.exe'),str(BUILD/'NeonForge.Core.dll'),str(self.root/'native-data'),'32','3'],capture_output=True,timeout=30)
        self.assertEqual(native.returncode,0,native.stderr)
        script=subprocess.run([str(BUILD/'nf_script_benchmark.exe'),'16','3'],capture_output=True,timeout=30)
        self.assertEqual(script.returncode,0,script.stderr)
        (self.evidence/'benchmark-results.json').write_bytes(native.stdout)
        (self.evidence/'script-benchmark-results.json').write_bytes(script.stdout)
        (self.evidence/'test-results.xml').write_bytes(b'<testsuite tests="1" failures="0" errors="0" skipped="0"><testcase name="fixture" time="0"><system-out>private fixture details</system-out></testcase></testsuite>')
        self.receipt()

    def receipt(self,source=SOURCE):
        release.record_verification(source,BUILD,self.evidence,['fixture'])

    def test_prepare_verify_and_modified_release_detection(self):
        output=self.root/'release'
        result=release.prepare(SOURCE,BUILD,self.evidence,output)
        self.assertFalse(result['game_tested'])
        self.assertEqual(release.verify(output)['version'],release.package.VERSION)
        self.assertNotIn(str(self.root),(output/'release.json').read_text())
        self.assertNotIn(b'private fixture',(output/'test-results.xml').read_bytes())
        self.assertTrue((output/'SHA256SUMS.txt').is_file())
        (output/'test-results.xml').write_bytes(b'changed')
        with self.assertRaises(release.ReleaseError):release.verify(output)
        (output/'test-results.xml').write_bytes(b'<testsuite tests="1" failures="1" errors="0" skipped="0"><testcase name="fixture"><failure/></testcase></testsuite>')
        files={p.name:p.read_bytes() for p in output.iterdir() if p.name!='SHA256SUMS.txt'}
        (output/'SHA256SUMS.txt').write_text(''.join(hashlib.sha256(data).hexdigest()+'  '+name+'\n' for name,data in sorted(files.items())))
        with self.assertRaises(release.ReleaseError):release.verify(output)

    def test_changed_source_cannot_replace_qualification_receipt(self):
        previous=(self.evidence/'verification.json').read_bytes()
        expected=release.source_hash(SOURCE)
        changed=self.root/'changed-source';changed.mkdir()
        (changed/'README.md').write_text('Original changed source fixture')
        with self.assertRaises(release.ReleaseError):
            release.record_verification(changed,BUILD,self.evidence,['fixture'],expected_source=expected)
        self.assertEqual((self.evidence/'verification.json').read_bytes(),previous)

    def test_failed_or_changed_evidence_cannot_publish(self):
        output=self.root/'release'
        (self.evidence/'test-results.xml').write_bytes(b'<testsuite tests="1"><testcase name="fixture"><failure/></testcase></testsuite>')
        with self.assertRaises(release.ReleaseError):release.prepare(SOURCE,BUILD,self.evidence,output)
        self.assertFalse(output.exists())
        self.receipt()
        with self.assertRaises(release.ReleaseError):release.prepare(SOURCE,BUILD,self.evidence,output)
        self.assertFalse(output.exists())

    def test_existing_destination_and_stale_source_version_are_preserved(self):
        output=self.root/'release';output.mkdir();(output/'keep').write_bytes(b'original')
        with self.assertRaises(release.ReleaseError):release.prepare(SOURCE,BUILD,self.evidence,output)
        self.assertEqual((output/'keep').read_bytes(),b'original')
        source=self.root/'source';source.mkdir()
        for name in ('CMakeLists.txt','README.md','src/host.cpp','src/kernel.cpp','docs/status.md','docs/api.md'):
            target=source/name;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(SOURCE/name,target)
        (source/'CMakeLists.txt').write_text('project(NeonForge VERSION 9.9.9 LANGUAGES C CXX)')
        with self.assertRaises(release.ReleaseError):release.check_version(source)

    def test_privacy_gate_rejects_sensitive_content(self):
        for payload in (b'contact '+b'private'+b'@'+b'example.invalid',b'path '+bytes([67,58,92])+b'Users'+bytes([92])+b'private',b'-----BEGIN '+b'PRIVATE KEY-----',bytes.fromhex('436f646578')):
            with self.assertRaises(release.checks.ContentError):release.checks.inspect(payload,'fixture.txt')

    def test_wide_text_is_scanned_without_joining_ascii_import_names(self):
        release.checks.inspect(bytes.fromhex('59415848405a004d535643503134302e646c6c00'),'module.dll')
        release.checks.inspect(bytes.fromhex('4e656f6e466f7267652e426f6f7473747261702e646c6c0040636f6d702e696400'),'module.lib')
        private=('private'+'@'+'example.invalid').encode('utf-16-le')
        with self.assertRaises(release.checks.ContentError):release.checks.inspect(private,'module.dll')
        with self.assertRaises(release.checks.ContentError):release.checks.inspect(release.checks.NUMERIC_CONTEXT,'runtime/nf_compiler.exe')


if __name__=='__main__':unittest.main()
