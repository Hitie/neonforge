"""Exercise complete original host cycles and reject invalid qualification evidence."""
import hashlib
import copy
import importlib.util
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import zipfile

BUILD=Path(sys.argv[1]).resolve();sys.argv=sys.argv[:1]
SOURCE=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(SOURCE/'tools'))
module_path=SOURCE/'tools/startup_benchmark.py'
assert module_path.exists(), 'Standalone process-cycle benchmark is not implemented'
spec=importlib.util.spec_from_file_location('startup_benchmark',module_path)
startup=importlib.util.module_from_spec(spec);spec.loader.exec_module(startup)
import package_sdk
import publication


class StartupTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp=tempfile.TemporaryDirectory(prefix='nf-startup-suite-',dir=BUILD)
        cls.root=Path(cls.temp.name)
        info=package_sdk.build_distributions(SOURCE,BUILD,cls.root/'dist')
        with zipfile.ZipFile(cls.root/'dist'/info['sdk']['name']) as archive:archive.extractall(cls.root/'original')
        cls.original=next((cls.root/'original').iterdir())

    @classmethod
    def tearDownClass(cls):cls.temp.cleanup()

    def setUp(self):
        self.temp_case=tempfile.TemporaryDirectory(prefix='case-',dir=self.root)
        self.addCleanup(self.temp_case.cleanup);self.case=Path(self.temp_case.name)
        self.sdk=self.case/'sdk';shutil.copytree(self.original,self.sdk)

    def test_fresh_and_reused_data_cycles_verify_original_mod_results(self):
        core=self.sdk/'runtime/NeonForge.Core.dll';before=core.read_bytes()
        report=startup.measure(self.sdk,samples=3,warmup=1,workspace=self.case)
        self.assertEqual(report['version'],package_sdk.VERSION)
        self.assertEqual(len(report['cases']),2)
        self.assertEqual(publication.report_summary(report),report)
        self.assertNotIn(str(self.case),json.dumps(report))
        for case in report['cases']:
            self.assertTrue(case['cleanup_verified'])
            self.assertEqual(case['verified_operations'],3)
            self.assertEqual(case['modules_started'],4)
            self.assertGreater(case['verified_callbacks_per_sample'],0)
            self.assertEqual(len(case['samples_ns_per_operation']),3)
            self.assertEqual(len(case['startup_samples_ns']),3)
            self.assertLessEqual(case['min_ns_per_operation'],case['median_ns_per_operation'])
            self.assertLessEqual(case['median_ns_per_operation'],case['p95_ns_per_operation'])
            for total,ready in zip(case['samples_ns_per_operation'],case['startup_samples_ns']):
                self.assertGreater(total,ready)
        self.assertEqual(core.read_bytes(),before)
        self.assertFalse((self.sdk/'data').exists())

    def test_changed_input_is_rejected_before_execution(self):
        path=self.sdk/'runtime/NeonForge.Core.dll';path.write_bytes(path.read_bytes()+b'changed')
        with mock.patch.object(startup,'_execute') as execute:
            with self.assertRaises(startup.StartupError):startup.measure(self.sdk,samples=1,warmup=0,workspace=self.case)
            execute.assert_not_called()

    def test_input_changed_during_measurement_cannot_produce_report(self):
        execute=startup._execute;changed=False
        def tamper(*args,**kwargs):
            nonlocal changed
            result=execute(*args,**kwargs)
            if not changed:
                path=self.sdk/'runtime/NeonForge.Core.dll';path.write_bytes(path.read_bytes()+b'changed');changed=True
            return result
        with mock.patch.object(startup,'_execute',side_effect=tamper):
            with self.assertRaises(startup.StartupError):startup.measure(self.sdk,samples=1,warmup=0,workspace=self.case)

    def test_version_mismatch_is_not_accepted(self):
        path=self.sdk/'SDK-INFO.json';info=json.loads(path.read_text());info['version']='0.1.19-dev.999';path.write_text(json.dumps(info))
        sums=self.sdk/'SHA256SUMS.txt';lines=sums.read_text().splitlines()
        sums.write_text('\n'.join(hashlib.sha256(path.read_bytes()).hexdigest()+'  SDK-INFO.json' if line.endswith('  SDK-INFO.json') else line for line in lines)+'\n')
        with self.assertRaises(startup.StartupError):startup.measure(self.sdk,samples=1,warmup=0,workspace=self.case)

    def test_false_work_cleanup_and_phase_claims_are_rejected(self):
        mods=self.case/'combined';mods.mkdir()
        for parent in ('mods','scripts'):
            for folder in (self.sdk/'examples'/parent).iterdir():shutil.copytree(folder,mods/folder.name)
        data=self.case/'verified-data'
        run=subprocess.run([str(self.sdk/'runtime/neonforge.exe'),'run',str(mods),str(data),'--profile','--ticks','3'],capture_output=True,timeout=30)
        self.assertEqual(run.returncode,0,run.stderr);report=json.loads(run.stdout)
        startup._verify(report,data,package_sdk.VERSION)
        for change in ('empty','cleanup','callback','incomplete','runtime','timing'):
            candidate=copy.deepcopy(report)
            if change=='empty':candidate['started']=0
            elif change=='cleanup':candidate['remaining_contexts']=1
            elif change=='callback':candidate['callbacks']=0
            elif change=='incomplete':candidate['profile']['complete']=False
            elif change=='runtime':candidate['profile']['runtime_version']='9.9.9'
            else:candidate['profile']['timings_ns']['startup_ready']=str(0xffffffffffffffff)
            with self.assertRaises(startup.StartupError):startup._verify(candidate,data,package_sdk.VERSION)
        (data/'settings/org.neonforge.lua.consumer/result.json').write_text('{"answer":0,"largest":"0"}')
        with self.assertRaises(startup.StartupError):startup._verify(report,data,package_sdk.VERSION)

    def test_shipped_cli_creates_clean_report_and_preserves_existing_output(self):
        output=self.case/'result.json';tool=self.sdk/'tools/startup_benchmark.py'
        run=subprocess.run([sys.executable,str(tool),'--sdk',str(self.sdk),'--samples','1','--warmup','0','--workspace',str(self.case),'--output',str(output)],capture_output=True,timeout=60)
        self.assertEqual(run.returncode,0,run.stderr)
        self.assertEqual(len(json.loads(output.read_bytes())['cases']),2)
        self.assertNotIn(str(self.case).encode(),run.stdout+run.stderr)
        original=output.read_bytes()
        again=subprocess.run([sys.executable,str(tool),'--sdk',str(self.sdk),'--samples','1','--output',str(output)],capture_output=True,timeout=30)
        self.assertNotEqual(again.returncode,0);self.assertEqual(output.read_bytes(),original)

    def test_unicode_workspace_and_invalid_counts(self):
        workspace=self.case/'work 夜';workspace.mkdir()
        report=startup.measure(self.sdk,samples=1,warmup=0,workspace=workspace)
        self.assertEqual(len(report['cases']),2)
        for samples,warmup in ((0,1),(32,1),(True,1),(1,-1),(1,4)):
            with self.assertRaises(startup.StartupError):startup.measure(self.sdk,samples=samples,warmup=warmup,workspace=self.case)


if __name__=='__main__':unittest.main()
