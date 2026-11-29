"""Original Lua session packages through the real standalone native host."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
BUILD=Path(sys.argv[1]).resolve();sys.argv=sys.argv[:1]
SOURCE=Path(__file__).resolve().parents[1]

class LuaSessionHostTests(unittest.TestCase):
    def setUp(self):
        temp=tempfile.TemporaryDirectory(prefix='nf-lua-session-',dir=BUILD);self.addCleanup(temp.cleanup)
        self.root=Path(temp.name);self.mods=self.root/'mods'
        shutil.copytree(SOURCE/'examples/sessions',self.mods)
        self.package=self.mods/'org.neonforge.lua.sessions'
    def run_host(self,ticks=2):
        run=subprocess.run([str(BUILD/'neonforge.exe'),'run',str(self.mods),str(self.root/'data'),'--ticks',str(ticks)],capture_output=True,timeout=15)
        self.assertTrue(run.stdout,run.stderr);report=json.loads(run.stdout)
        self.assertEqual(report['remaining_contexts'],0,report)
        self.assertEqual(report['remaining_tasks'],0,report)
        self.assertEqual(report['remaining_subscriptions'],0,report)
        return run,report
    def test_original_session_example_runs_and_cleans_both_scopes(self):
        run,_=self.run_host();self.assertEqual(run.returncode,0,run.stdout+run.stderr)
        saved=self.root/'data/settings/org.neonforge.lua.sessions/session.json'
        self.assertEqual(json.loads(saved.read_text()),{'generation':'1','answer':42,'game_tested':False})
    def test_unpumped_scoped_work_is_cancelled_during_shutdown(self):
        run,_=self.run_host(0);self.assertEqual(run.returncode,0,run.stdout+run.stderr)
        self.assertFalse((self.root/'data/settings/org.neonforge.lua.sessions/session.json').exists())
    def test_partial_start_fault_removes_pending_scoped_callbacks(self):
        (self.package/'init.lua').write_text("nf.session.on('scope.event',function() error('must not run') end); nf.session.defer(function() error('must not run') end); error('original partial start')")
        run,report=self.run_host();self.assertNotEqual(run.returncode,0)
        self.assertIn('original partial start',report['failure'])

if __name__=='__main__':unittest.main()
