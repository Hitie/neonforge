"""Allowlisted support output from explicit, bounded SDK/runtime inputs."""
from pathlib import Path
import hashlib
import json
import subprocess
import sys
import tempfile
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import support_report as reports


class SupportReportTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='nf-report-',dir=Path.cwd())
        self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)
        self.sdk=self.root/'sdk';self.sdk.mkdir();(self.sdk/'runtime').mkdir()
        self.info={'format':1,'product':'NEONFORGE Core','version':'0.1.14-dev.1','abi':1,'engine_adapter_ready':False,'game_tested':False}
        self.payloads={'SDK-INFO.json':json.dumps(self.info).encode()}
        for name in reports.ARTIFACTS.values():self.payloads[name]=b'original fixture bytes'
        self.publish()

    def publish(self):
        for name,data in self.payloads.items():
            (self.sdk/name).parent.mkdir(parents=True,exist_ok=True)
            (self.sdk/name).write_bytes(data)
        (self.sdk/'SHA256SUMS.txt').write_text(''.join(hashlib.sha256(data).hexdigest()+'  '+name+'\n' for name,data in self.payloads.items()))

    def runtime(self):
        return dict(product='NEONFORGE Core',version=self.info['version'],mode='standalone; engine services unavailable',started=1,load_order=['example.original'],remaining_contexts=0,remaining_tasks=0,remaining_subscriptions=0,callbacks=1,callback_errors=0,callback_nanoseconds='123',failure='')

    def test_default_is_deterministic_and_does_not_read_unrelated_files(self):
        (self.sdk/'settings.json').write_bytes(b'not JSON and must not be read')
        first=reports.create_report(self.sdk)
        self.assertEqual(first,reports.create_report(self.sdk))
        self.assertIsNone(first['runtime'])
        self.assertEqual(first['sdk_integrity']['status'],'match')
        self.assertNotIn(str(self.root),json.dumps(first))
        self.assertEqual(first['sdk_version'],self.info['version'])

    def test_optional_runtime_copies_only_numeric_status_not_private_strings(self):
        private='private-sentinel'+'@'+'example.invalid'
        runtime=self.runtime();runtime.update(failure=private,load_order=[private],logs=[private],path=str(self.root),environment=dict(account=private))
        path=self.root/'explicit.json';path.write_text(json.dumps(runtime))
        result=reports.create_report(self.sdk,path);encoded=json.dumps(result)
        self.assertNotIn(private,encoded);self.assertNotIn(str(self.root),encoded)
        self.assertTrue(result['runtime']['failed'])
        self.assertEqual(result['runtime']['counts']['started'],'1')
        self.assertNotIn('load_order',result['runtime'])

    def test_modified_and_missing_artifacts_have_explicit_states(self):
        (self.sdk/reports.ARTIFACTS['core']).write_bytes(b'changed')
        (self.sdk/reports.ARTIFACTS['compiler']).unlink()
        result=reports.create_report(self.sdk)
        states={entry['artifact']:entry['state'] for entry in result['sdk_integrity']['files']}
        self.assertEqual(states['core'],'modified');self.assertEqual(states['compiler'],'missing')
        self.assertEqual(result['sdk_integrity']['status'],'mismatch')

    def test_malformed_unknown_or_oversized_inputs_fail_without_raw_output(self):
        bad=self.root/'explicit.json'
        for data in (b'{"product":"x","product":"y"}',b' '*1048577,b'{',b'[]'):
            bad.write_bytes(data)
            with self.assertRaises(reports.ReportError):reports.create_report(self.sdk,bad)
            run=subprocess.run([sys.executable,str(Path(reports.__file__)),str(self.sdk),'--runtime-report',str(bad)],capture_output=True,timeout=20)
            self.assertEqual(run.returncode,1);self.assertFalse(run.stdout)
            self.assertNotIn(str(self.root).encode(),run.stderr)
        runtime=self.runtime();runtime['started']=True;bad.write_text(json.dumps(runtime))
        with self.assertRaises(reports.ReportError):reports.create_report(self.sdk,bad)
        self.payloads['SDK-INFO.json']=b'{"format":1,"unexpected":"private"}';self.publish()
        with self.assertRaises(reports.ReportError):reports.create_report(self.sdk)

    def test_checksum_index_ambiguity_and_unchecked_metadata_are_refused(self):
        index=self.sdk/'SHA256SUMS.txt';original=index.read_bytes()
        index.write_bytes(original+original.splitlines()[0]+b'\n')
        with self.assertRaises(reports.ReportError):reports.create_report(self.sdk)
        index.write_bytes(original)
        (self.sdk/'SDK-INFO.json').write_bytes(b'{}')
        with self.assertRaises(reports.ReportError):reports.create_report(self.sdk)

    def test_hardlinked_inputs_are_refused_and_version_mismatch_is_explicit(self):
        import os
        runtime=self.runtime();runtime['version']='0.1.1';source=self.root/'host.json';source.write_text(json.dumps(runtime))
        report=reports.create_report(self.sdk,source)
        self.assertFalse(report['runtime']['matches_sdk_version'])
        alias=self.root/'alias';os.link(self.sdk/reports.ARTIFACTS['core'],alias)
        with self.assertRaises(reports.ReportError):reports.create_report(self.sdk)


if __name__=='__main__':unittest.main()
