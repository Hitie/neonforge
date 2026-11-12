"""Versioned settings migration with real interruption and namespace checks."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import settings_migrations as migration


class MigrationTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='nf-mig-',dir=Path.cwd())
        self.addCleanup(self.temp.cleanup);self.root=Path(self.temp.name)
        self.file=self.root/'options.json';self.file.write_text('{"schema_version":1,"old":7,"custom":{"keep":true}}')

    def test_unknown_values_and_simultaneous_renames_survive(self):
        result=migration.migrate(self.file,1,2,{'old':'new'},{'enabled':True})
        self.assertEqual(result,{'schema_version':2,'new':7,'custom':{'keep':True},'enabled':True})
        self.assertEqual(result,json.loads(self.file.read_bytes()))
        self.assertEqual(migration.recover(self.root)['recovered'],0)
        self.file.write_text('{"schema_version":2,"a":1,"b":2}')
        self.assertEqual(migration.migrate(self.file,2,3,{'a':'b','b':'a'},{}),{'schema_version':3,'a':2,'b':1})

    def test_invalid_migrations_preserve_the_original(self):
        before=self.file.read_bytes()
        for args in [(1,2,{'old':'custom'},{}),(1,2,{}, {'schema_version':9}),(True,2,{},{}),(1,1,{},{}),(1,2,{'old':'x','custom':'x'},{}),(1,2,{}, {'large':'x'*1048576})]:
            with self.assertRaises(migration.MigrationError):migration.migrate(self.file,*args)
            self.assertEqual(self.file.read_bytes(),before)

    def kill_at(self,stage,operation='migrate',during=None):
        signal=self.root/'signal';signal.unlink(missing_ok=True)
        helper=Path(__file__).with_name('settings_kill_helper.py')
        child=subprocess.Popen([sys.executable,str(helper),str(self.file),stage,str(signal),operation],stdout=subprocess.PIPE,stderr=subprocess.PIPE)
        try:
            end=time.monotonic()+15
            while not signal.exists() and child.poll() is None and time.monotonic()<end:time.sleep(.01)
            if not signal.exists():
                child.kill();_,err=child.communicate(timeout=10);self.fail('missing boundary '+stage+': '+err.decode(errors='replace')[-600:])
            if during:during()
            child.kill();child.communicate(timeout=10)
        finally:
            if child.poll() is None:child.kill();child.communicate(timeout=10)

    def test_process_kill_recovery_keeps_old_or_committed_new_version(self):
        for stage,version in [('image:after:0:half',1),('journal',1),('apply:vacated:0',1),('apply:published:0',1),('terminal:flushed',1),('committed',2),('cleanup:0',2)]:
            with self.subTest(stage=stage):
                self.file.write_text('{"schema_version":1,"old":7,"custom":{"keep":true}}')
                self.kill_at(stage);migration.recover(self.root)
                result=json.loads(self.file.read_bytes());self.assertEqual(result['schema_version'],version)
                self.assertTrue(result['custom']['keep'])
                self.assertEqual(result.get('new' if version==2 else 'old'),7)

    def test_recovery_can_be_interrupted_and_automatic_migration_recovery(self):
        self.kill_at('apply:published:0');self.kill_at('rollback:vacated:0','recover')
        result=migration.migrate(self.file,1,2,{'old':'new'}, {})
        self.assertEqual(result['new'],7);self.assertEqual(result['schema_version'],2)

    def test_different_files_unicode_and_case_variants_do_not_cross_write(self):
        other=self.root/'other.json';other.write_text('{"schema_version":1,"old":9}')
        self.kill_at('apply:vacated:0')
        migration.migrate(other,1,2,{'old':'new'}, {})
        self.assertEqual(json.loads(self.file.read_bytes())['schema_version'],1)
        self.assertEqual(json.loads(other.read_bytes())['new'],9)
        unicode=self.root/'设置.json';unicode.write_text('{"schema_version":1,"old":11}')
        migration.migrate(unicode,1,2,{'old':'new'}, {})
        self.assertEqual(json.loads(unicode.read_bytes())['new'],11)
        migration.migrate(self.root/'OTHER.JSON',2,3,{'new':'again'}, {})
        self.assertEqual(json.loads(other.read_bytes())['again'],9)

    def test_foreign_edits_and_hardlinks_are_preserved(self):
        self.kill_at('apply:published:0');self.file.write_bytes(b'{"custom":"edited"}')
        with self.assertRaises(migration.MigrationError):migration.recover(self.root)
        self.assertEqual(self.file.read_bytes(),b'{"custom":"edited"}')
        self.file.write_bytes(next((self.root/'.nf-settings').rglob('after-0')).read_bytes())
        migration.recover(self.root)
        alias=self.root/'alias';os.link(self.file,alias)
        with self.assertRaises(migration.MigrationError):migration.migrate(self.file,1,2,{}, {})

    def test_journal_cannot_address_another_settings_file(self):
        other=self.root/'other.json';other.write_bytes(b'private other data')
        self.kill_at('apply:published:0')
        journal=next((self.root/'.nf-settings').rglob('journal.json'));original=journal.read_bytes()
        value=json.loads(original);value['entries'][0]['path']='other.json';journal.write_text(json.dumps(value))
        with self.assertRaises(migration.MigrationError):migration.recover(self.root)
        self.assertEqual(other.read_bytes(),b'private other data')
        journal.write_bytes(original);migration.recover(self.root)
        self.assertEqual(json.loads(self.file.read_bytes())['schema_version'],1)

    def test_invalid_unicode_nonfinite_values_and_boolean_versions_are_preserved(self):
        for raw in (b'{"schema_version":1,"text":"\\ud800"}',b'{"schema_version":1,"value":1e999}',b'{"schema_version":true}'):
            self.file.write_bytes(raw)
            with self.assertRaises(migration.MigrationError):migration.migrate(self.file,1,2,{}, {})
            self.assertEqual(self.file.read_bytes(),raw)

    def test_linked_state_directory_and_concurrent_migration_are_refused(self):
        outside=self.root/'outside';outside.mkdir();link=self.root/'.nf-settings'
        result=subprocess.run(['cmd','/d','/c','mklink','/J',str(link),str(outside)],capture_output=True,creationflags=subprocess.CREATE_NO_WINDOW)
        self.assertEqual(result.returncode,0,result.stderr)
        try:
            with self.assertRaises(migration.MigrationError):migration.migrate(self.file,1,2,{}, {})
            self.assertEqual(list(outside.iterdir()),[])
        finally:os.rmdir(link)
        other=self.root/'other.json';other.write_text('{"schema_version":1}')
        def second():
            result=subprocess.run([sys.executable,str(Path(__file__).resolve().parents[1]/'tools/forge.py'),'migrate-settings',str(other),'--from-version','1','--to-version','2'],capture_output=True,timeout=4)
            self.assertEqual(result.returncode,1,result.stderr)
            self.assertNotIn(b'Traceback',result.stderr)
        self.kill_at('journal',during=second);migration.recover(self.root)
        self.assertEqual(json.loads(other.read_bytes())['schema_version'],1)

    def test_cli_returns_status_without_unknown_settings_values(self):
        self.file.write_text('{"schema_version":1,"private":"do-not-print-this-value"}')
        result=subprocess.run([sys.executable,str(Path(__file__).resolve().parents[1]/'tools/forge.py'),'migrate-settings',str(self.file),'--from-version','1','--to-version','2'],capture_output=True,timeout=10)
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertNotIn(b'do-not-print-this-value',result.stdout)
        self.assertEqual(json.loads(self.file.read_bytes())['private'],'do-not-print-this-value')


if __name__=='__main__':unittest.main()
