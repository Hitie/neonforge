"""Owned-file transactions, profiles and real process interruption on Windows."""
import importlib.util
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile

TOOLS = Path(__file__).resolve().parents[1] / 'tools'
sys.path.insert(0, str(TOOLS))
import forge


class PackageRecoveryTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='nf-package-', dir=Path.cwd())
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.store = self.root / 'store'
        self.store.mkdir()
        self.package = self.root / 'original.zip'
        self.make_package(b'old', '1.0.0')

    def make_package(self, value, version):
        with zipfile.ZipFile(self.package, 'w') as z:
            z.writestr('manifest.json', json.dumps(dict(id='example.original',name='Original',version=version,api=1,entry='plugin.dll')))
            z.writestr('plugin.dll',value)
            z.writestr('extra.txt',value)

    @property
    def payload(self):
        return self.store / 'neonforge/mods/example.original/plugin.dll'

    def test_recovery_is_available_and_persistent_lock_does_not_mean_busy(self):
        forge.install(self.package,self.store)
        self.assertEqual(forge.recover(self.store)['recovered'],0)
        self.assertTrue((self.store/'neonforge/.manager.lock').is_file())
        forge.install(self.package,self.store)
        self.assertEqual(self.payload.read_bytes(),b'old')

    def test_profiles_isolate_payload_and_preserve_settings(self):
        outside=self.store/'unrelated.txt';outside.write_bytes(b'untouched')
        forge.profile_create(self.store,'testing')
        forge.install(self.package,self.store,profile='testing')
        selected=self.store/'neonforge/profiles/testing/mods/example.original/plugin.dll'
        self.assertEqual(selected.read_bytes(),b'old')
        self.assertFalse(self.payload.exists())
        forge.profile_select(self.store,'testing')
        self.make_package(b'new','1.1.0');forge.install(self.package,self.store)
        self.assertEqual(selected.read_bytes(),b'new')
        settings=self.store/'neonforge/profiles/testing/settings/example.original';settings.mkdir(parents=True)
        (settings/'options.json').write_bytes(b'custom')
        forge.uninstall('example.original',self.store)
        self.assertEqual((settings/'options.json').read_bytes(),b'custom')
        self.assertEqual(outside.read_bytes(),b'untouched')
        self.assertEqual(forge.profile_list(self.store)['selected'],'testing')

    def test_unknown_profile_and_modified_files_fail_without_mutation(self):
        with self.assertRaises(forge.ForgeError):forge.install(self.package,self.store,profile='../other')
        self.assertFalse((self.store/'neonforge').exists())
        forge.install(self.package,self.store);self.payload.write_bytes(b'custom')
        self.make_package(b'new','1.1.0')
        with self.assertRaises(forge.ForgeError):forge.install(self.package,self.store)
        self.assertEqual(self.payload.read_bytes(),b'custom')
        result=forge.uninstall('example.original',self.store)
        self.assertIn('plugin.dll',result['preserved']);self.assertEqual(self.payload.read_bytes(),b'custom')

    def test_profile_selection_preserves_unrecognized_existing_marker(self):
        forge.profile_create(self.store,'testing')
        marker=self.store/'neonforge/active-profile.json';marker.write_bytes(b'{"custom":"keep"}')
        with self.assertRaises(forge.ForgeError):forge.profile_select(self.store,'testing')
        self.assertEqual(marker.read_bytes(),b'{"custom":"keep"}')

    def test_real_kill_before_and_after_commit_then_automatic_recovery(self):
        for stage,expected in [('image:after:0:half',b'old'),('journal-write:flushed',b'old'),('journal',b'old'),('apply:vacated:0',b'old'),('apply:published:2',b'old'),('terminal:flushed',b'old'),('committed',b'new'),('cleanup:0',b'new')]:
            with self.subTest(stage=stage):
                self.make_package(b'old','1.0.0');forge.install(self.package,self.store)
                self.make_package(b'new','1.1.0');self.kill_at(stage)
                forge.recover(self.store)
                self.assertEqual(self.payload.read_bytes(),expected)
                self.assert_consistent(expected)
                self.assertEqual(list((self.store/'neonforge/.transactions').iterdir()),[])

    def assert_consistent(self,expected):
        folder=self.payload.parent
        self.assertEqual((folder/'extra.txt').read_bytes(),expected)
        receipt=json.loads((self.store/'neonforge/receipts/example.original.json').read_bytes())
        self.assertEqual(receipt['version'],'1.0.0' if expected==b'old' else '1.1.0')
        for name,digest in receipt['files'].items():
            self.assertEqual(hashlib.sha256((folder/name).read_bytes()).hexdigest(),digest)

    def pending(self):
        return next((self.store/'neonforge/.transactions').iterdir())

    def test_interrupted_recovery_can_itself_be_restarted(self):
        for stage in ('rollback:vacated:2','rollback:published:2','rolled-back','cleanup:0'):
            with self.subTest(stage=stage):
                self.make_package(b'old','1.0.0');forge.install(self.package,self.store)
                self.make_package(b'new','1.1.0');self.kill_at('apply:published:2')
                self.kill_at(stage,'recover')
                forge.recover(self.store);self.assert_consistent(b'old')

    def test_foreign_edits_and_damaged_images_block_before_recovery_writes(self):
        forge.install(self.package,self.store);self.make_package(b'new','1.1.0')
        self.kill_at('apply:published:2');self.payload.write_bytes(b'foreign')
        with self.assertRaises(forge.ForgeError):forge.recover(self.store)
        self.assertEqual(self.payload.read_bytes(),b'foreign')
        self.payload.write_bytes(b'new')
        backup=self.pending()/'before-2';backup.write_bytes(b'damaged')
        with self.assertRaises(forge.ForgeError):forge.recover(self.store)
        self.assertEqual(self.payload.read_bytes(),b'new')
        self.assertTrue(backup.exists())

    def test_unknown_transaction_file_is_retained_before_any_rollback(self):
        forge.install(self.package,self.store);self.make_package(b'new','1.1.0');self.kill_at('apply:published:2')
        note=self.pending()/'unexpected.txt';note.write_bytes(b'keep')
        with self.assertRaises(forge.ForgeError):forge.recover(self.store)
        self.assertEqual(note.read_bytes(),b'keep');self.assertEqual(self.payload.read_bytes(),b'new')

    def test_journal_cannot_target_unrelated_files_or_internal_state(self):
        forge.install(self.package,self.store);self.make_package(b'new','1.1.0');self.kill_at('journal')
        marker=self.pending()/'journal.json';original=marker.read_bytes()
        for path in ('../outside','unrelated.txt','neonforge/.manager.json','neonforge/settings/custom.json','neonforge/.transactions/other'):
            data=json.loads(original);data['entries'][0]['path']=path;marker.write_text(json.dumps(data))
            with self.assertRaises(forge.ForgeError):forge.recover(self.store)
            self.assertEqual(self.payload.read_bytes(),b'old')
        marker.write_bytes(original);forge.recover(self.store);self.assert_consistent(b'old')

    def test_concurrent_manager_is_refused_while_first_process_owns_lock(self):
        forge.install(self.package,self.store);self.make_package(b'new','1.1.0')
        def second():
            run=subprocess.run([sys.executable,str(TOOLS/'forge.py'),'recover','--root',str(self.store)],capture_output=True,timeout=4)
            self.assertEqual(run.returncode,1,run.stderr)
            self.assertNotIn(b'Traceback',run.stderr)
        self.kill_at('journal',during=second);forge.recover(self.store);self.assert_consistent(b'old')

    def test_hardlinked_payload_and_readonly_pending_dryrun_preserve_data(self):
        forge.install(self.package,self.store);alias=self.root/'alias';os.link(self.payload,alias)
        self.make_package(b'new','1.1.0')
        with self.assertRaises(forge.ForgeError):forge.install(self.package,self.store)
        self.assertEqual(alias.read_bytes(),b'old');alias.unlink()
        self.kill_at('journal')
        before={p.name:p.read_bytes() for p in self.pending().iterdir()}
        with self.assertRaises(forge.ForgeError):forge.install(self.package,self.store,dry_run=True)
        self.assertEqual(before,{p.name:p.read_bytes() for p in self.pending().iterdir()})
        # An ordinary mutation performs recovery before planning its update.
        forge.install(self.package,self.store);self.assert_consistent(b'new')

    def test_initial_marker_interruption_does_not_publish_partial_ownership(self):
        self.kill_at('owner:half')
        forge.recover(self.store);forge.install(self.package,self.store);self.assert_consistent(b'old')

    def test_linked_transaction_directory_is_refused_before_initialization(self):
        base=self.store/'neonforge';base.mkdir();outside=self.root/'outside';outside.mkdir()
        link=base/'.transactions'
        junction=False
        try:os.symlink(outside,link,target_is_directory=True)
        except OSError:
            result=subprocess.run(['cmd','/d','/c','mklink','/J',str(link),str(outside)],capture_output=True,creationflags=subprocess.CREATE_NO_WINDOW)
            if result.returncode:self.skipTest('directory link creation unavailable')
            junction=True
        try:
            with self.assertRaises(forge.ForgeError):forge.recover(self.store)
            self.assertFalse((base/'.manager.json').exists())
            self.assertEqual(list(outside.iterdir()),[])
        finally:
            if junction:os.rmdir(link)
            else:link.unlink()

    def test_first_install_uninstall_and_profile_markers_survive_kills(self):
        original=self.store
        for operation in ('install','uninstall','profile-create','profile-select'):
            for stage in ('apply:published:0','committed'):
                with self.subTest(operation=operation,stage=stage):
                    self.store=self.root/(operation+'-'+stage.replace(':','-'));self.store.mkdir()
                    if operation=='uninstall':forge.install(self.package,self.store)
                    if operation=='profile-select':forge.profile_create(self.store,'testing')
                    self.kill_at(stage,operation);forge.recover(self.store)
                    committed=stage=='committed'
                    if operation=='install':
                        self.assertEqual(self.payload.exists(),committed)
                        if committed:self.assert_consistent(b'old')
                    elif operation=='uninstall':
                        self.assertEqual(self.payload.exists(),not committed)
                        if not committed:self.assert_consistent(b'old')
                    elif operation=='profile-create':
                        self.assertEqual('testing' in forge.profile_list(self.store)['profiles'],committed)
                    else:self.assertEqual(forge.profile_list(self.store)['selected'],'testing' if committed else 'default')
        self.store=original

    def kill_at(self,stage,operation='install',during=None):
        signal=self.root/'paused';signal.unlink(missing_ok=True)
        child=subprocess.Popen([sys.executable,str(Path(__file__).with_name('package_kill_helper.py')),str(TOOLS),str(self.store),str(self.package),stage,str(signal),operation],stdout=subprocess.PIPE,stderr=subprocess.PIPE)
        try:
            end=time.monotonic()+15
            while not signal.exists() and child.poll() is None and time.monotonic()<end:time.sleep(.01)
            if not signal.exists():
                child.kill();out,err=child.communicate(timeout=10)
                self.fail('child did not reach '+stage+': '+err.decode(errors='replace')[-1000:])
            if during:during()
            child.kill();child.communicate(timeout=10)
        finally:
            if child.poll() is None:child.kill();child.communicate(timeout=10)


if __name__=='__main__':unittest.main()
