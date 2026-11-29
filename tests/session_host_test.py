"""Real native session owners across normal, partial-start and held-worker shutdown."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import unittest

BUILD=Path(sys.argv[1]).resolve();sys.argv=sys.argv[:1]

class SessionHostTests(unittest.TestCase):
    def run_case(self,binary):
        temp=tempfile.TemporaryDirectory(prefix='nf-session-',dir=BUILD);self.addCleanup(temp.cleanup)
        root=Path(temp.name);mods=root/'mods';package=mods/'original';package.mkdir(parents=True)
        shutil.copy2(BUILD/binary,package/'plugin.dll')
        (package/'manifest.json').write_text(json.dumps({'id':'org.neonforge.sessiontest','name':'Original session fixture','version':'0.1.0','api':1,'entry':'plugin.dll','capabilities':[{'name':'nf.sessions','version':1}]}))
        before=time.monotonic()
        run=subprocess.run([str(BUILD/'neonforge.exe'),'run',str(mods),str(root/'data'),'--ticks','2'],capture_output=True,timeout=12)
        elapsed=time.monotonic()-before
        logs='\n'.join(p.read_text() for p in (root/'data').rglob('*.jsonl'))
        self.assertTrue(run.stdout,run.stderr)
        return run,json.loads(run.stdout),logs,elapsed
    def test_session_is_active_during_start_and_ready_then_drains_before_stop(self):
        run,report,logs,_=self.run_case('nf_session_plugin.dll')
        self.assertEqual(run.returncode,0,run.stdout+run.stderr)
        self.assertEqual(report['remaining_contexts'],0)
        self.assertIn('session start owned',logs)
        self.assertIn('session ready active',logs);self.assertIn('session stop drained',logs)
        self.assertNotIn('unexpected session completion',logs);self.assertNotIn('session stop unsafe',logs)
    def test_partial_start_cancels_session_work_before_stop(self):
        run,report,logs,_=self.run_case('nf_session_partial_plugin.dll')
        self.assertNotEqual(run.returncode,0)
        self.assertEqual(report['remaining_contexts'],0)
        self.assertIn('session start owned',logs)
        self.assertIn('session stop drained',logs);self.assertNotIn('session stop unsafe',logs)
    def test_held_worker_refuses_native_stop_and_manual_unload_after_bounded_retry(self):
        run,report,logs,elapsed=self.run_case('nf_session_held_plugin.dll')
        self.assertNotEqual(run.returncode,0)
        self.assertIn('session cleanup',report['failure'])
        self.assertGreater(report['remaining_contexts'],0)
        self.assertIn('session start owned',logs)
        self.assertIn(b'Unsafe to unload',run.stderr)
        self.assertNotIn('session stop drained',logs);self.assertNotIn('session stop unsafe',logs)
        self.assertLess(elapsed,5)

if __name__=='__main__':unittest.main()
