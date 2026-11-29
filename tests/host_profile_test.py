"""Measure real standalone phases while preserving default and failed cleanup behavior."""
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

BUILD=Path(sys.argv[1]).resolve();sys.argv=sys.argv[:1]
SOURCE=Path(__file__).resolve().parents[1]
HOST=BUILD/'neonforge.exe'
PHASES={'discovery','dependency_resolution','core_load','runtime_create','module_prepare',
        'module_start','startup_ready','ticks','shutdown','run_total'}


class ProfileTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='nf-profile-',dir=BUILD)
        self.addCleanup(self.temp.cleanup);self.root=Path(self.temp.name)
        self.mods=self.root/'mods';self.mods.mkdir()
        self.data=self.root/'data'

    def examples(self):
        for role,binary in (('provider','nf_example.dll'),('consumer','nf_consumer.dll')):
            raw=(SOURCE/'examples/manifests'/f'{role}.json').read_bytes();manifest=json.loads(raw)
            folder=self.mods/manifest['id'];folder.mkdir();(folder/'manifest.json').write_bytes(raw)
            shutil.copy2(BUILD/binary,folder/'plugin.dll')
        for folder in (SOURCE/'examples/scripts').iterdir():shutil.copytree(folder,self.mods/folder.name)

    def native(self,binary,identifier):
        folder=self.mods/identifier;folder.mkdir()
        shutil.copy2(BUILD/binary,folder/'plugin.dll')
        (folder/'manifest.json').write_text(json.dumps({'id':identifier,'name':'Original lifecycle fixture','version':'0.1.0','api':1,'entry':'plugin.dll'}))

    def run_host(self,*options):
        return subprocess.run([str(HOST),'run',str(self.mods),str(self.data),*options],cwd=self.root,capture_output=True,timeout=20)

    def phases(self,report,complete=True):
        profile=report['profile'];self.assertEqual(profile['format'],1)
        self.assertEqual(profile['clock'],'std::chrono::steady_clock')
        self.assertIs(profile['complete'],complete)
        timings=profile['timings_ns']
        if complete:self.assertEqual(set(timings),PHASES)
        self.assertTrue({'shutdown','run_total'}<=set(timings))
        for value in timings.values():
            self.assertIsInstance(value,str);self.assertRegex(value,r'^(0|[1-9][0-9]{0,19})$')
            self.assertLessEqual(int(value),0xffffffffffffffff)
        values={key:int(value) for key,value in timings.items()}
        self.assertTrue(all(value<=values['run_total'] for value in values.values()))
        if complete:
            startup=sum(values[key] for key in ('discovery','dependency_resolution','core_load','runtime_create','module_prepare','module_start'))
            self.assertGreaterEqual(values['startup_ready'],startup)
            self.assertGreaterEqual(values['run_total'],values['startup_ready']+values['ticks']+values['shutdown'])

    def test_original_native_lua_work_and_phase_bounds(self):
        self.examples();run=self.run_host('--ticks','3','--profile')
        self.assertEqual(run.returncode,0,run.stderr);report=json.loads(run.stdout)
        self.assertEqual(report['started'],4);self.assertEqual(report['callback_errors'],0)
        self.assertEqual(report['failure'],'');self.phases(report)
        for key in ('remaining_contexts','remaining_tasks','remaining_subscriptions'):self.assertEqual(report[key],0)
        for identifier in ('org.neonforge.consumer','org.neonforge.lua.consumer'):
            self.assertEqual(json.loads((self.data/'settings'/identifier/'result.json').read_text())['answer'],42)
        self.assertEqual(json.loads((self.data/'settings/org.neonforge.lua.consumer/result.json').read_text())['largest'],'18446744073709551615')
        self.assertNotIn(str(self.root).encode(),run.stdout)

    def test_profile_flag_order_and_default_output_contract(self):
        self.examples();plain=self.run_host('--ticks','3')
        self.assertEqual(plain.returncode,0,plain.stderr);before=json.loads(plain.stdout)
        self.assertNotIn('profile',before)
        run=self.run_host('--profile','--ticks','3')
        self.assertEqual(run.returncode,0,run.stderr);after=json.loads(run.stdout);self.phases(after)
        self.assertEqual(set(after)-{'profile'},set(before))
        for key in set(before)-{'callback_nanoseconds'}:self.assertEqual(before[key],after[key])

    def test_invalid_duplicate_and_unknown_flags_do_not_start_modules(self):
        self.examples()
        for options in (('--profile','--profile'),('--ticks','1','--ticks','2'),('--profile','--unknown'),('--ticks',),('--ticks','-1')):
            run=self.run_host(*options)
            self.assertNotEqual(run.returncode,0)
            self.assertFalse((self.data/'settings').exists())

    def test_failed_native_start_has_incomplete_profile_and_clean_counters(self):
        self.native('nf_failing.dll','org.neonforge.example')
        run=self.run_host('--profile')
        self.assertEqual(run.returncode,1,run.stderr);report=json.loads(run.stdout)
        self.assertTrue(report['failure']);self.phases(report,False)
        for key in ('remaining_contexts','remaining_tasks','remaining_subscriptions'):self.assertEqual(report[key],0)

    def test_orphan_worker_preserves_unsafe_unload_behavior(self):
        self.native('nf_jobs_orphan_plugin.dll','org.neonforge.jobs.orphan')
        run=self.run_host('--ticks','2','--profile')
        self.assertEqual(run.returncode,1,run.stderr);self.assertIn(b'Unsafe to unload',run.stderr)
        report=json.loads(run.stdout);self.assertEqual(report['remaining_contexts'],1);self.phases(report,False)

    def test_empty_host_can_profile_without_claiming_mod_work(self):
        run=self.run_host('--profile','--ticks','0')
        self.assertEqual(run.returncode,0,run.stderr);report=json.loads(run.stdout)
        self.assertEqual(report['started'],0);self.assertEqual(report['callbacks'],0);self.phases(report)


if __name__=='__main__':unittest.main()
