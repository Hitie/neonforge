"""Bind original fixture identities without accepting an external target."""
from dataclasses import replace, FrozenInstanceError
import hashlib
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest import mock
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import window_smoke as smoke
import window_identity as identity

class IdentityTests(unittest.TestCase):
    def test_live_binding_is_immutable_and_matches_pinned_bytes(self):
        with smoke.Fixture() as f, identity.bind_fixture(f.info,f.child,f.build) as binding:
            binding.verify()
            desc=binding.descriptor
            self.assertGreater(desc.process_started,0)
            self.assertGreater(desc.thread_started,0)
            self.assertEqual(desc.image.sha256,hashlib.sha256((f.build/'nf_window_host.exe').read_bytes()).hexdigest())
            self.assertEqual(desc.core.sha256,hashlib.sha256((f.build/'NeonForge.Core.dll').read_bytes()).hexdigest())
            with self.assertRaises(FrozenInstanceError):desc.pid=1
            for label in ['pid=','window=','volume=','process_started=','sid=']:
                self.assertNotIn(label,repr(desc))
    def test_wrong_window_thread_is_refused_before_opening_that_thread(self):
        with smoke.Fixture() as f:
            info={**f.info,'tid':f.info['tid']+1}
            with mock.patch.object(identity.k,'OpenThread',wraps=identity.k.OpenThread) as opened:
                with self.assertRaises(identity.IdentityError):identity.bind_fixture(info,f.child,f.build)
                opened.assert_not_called()
    def test_partial_capture_releases_its_new_handles(self):
        smoke.prototype(smoke.k,'GetProcessHandleCount',smoke.w.BOOL,smoke.w.HANDLE,smoke.c.POINTER(smoke.w.DWORD))
        def count():
            value=smoke.w.DWORD();self.assertTrue(smoke.k.GetProcessHandleCount(smoke.k.GetCurrentProcess(),smoke.c.byref(value)));return value.value
        with smoke.Fixture() as f:
            before=count()
            with mock.patch.object(identity,'_security',side_effect=identity.IdentityError('fixture capture failure')):
                with self.assertRaises(identity.IdentityError):identity.bind_fixture(f.info,f.child,f.build)
            self.assertEqual(count(),before)
    def test_descriptor_drift_is_refused(self):
        with smoke.Fixture() as f, identity.bind_fixture(f.info,f.child,f.build) as binding:
            original=binding.descriptor
            for field in ['pid','tid','process_started','thread_started','window']:
                with self.subTest(field=field):
                    binding.descriptor=replace(original,**{field:getattr(original,field)+1})
                    with self.assertRaises(identity.IdentityError):binding.verify()
            binding.descriptor=original
            binding.verify()
    def test_security_context_drift_is_refused(self):
        with smoke.Fixture() as f, identity.bind_fixture(f.info,f.child,f.build) as binding:
            original=binding.descriptor
            for field,value in [('sid',b'changed'),('integrity',original.security.integrity+1),('session',original.security.session+1)]:
                with self.subTest(field=field):
                    binding.descriptor=replace(original,security=replace(original.security,**{field:value}))
                    with self.assertRaises(identity.IdentityError):binding.verify()
            binding.descriptor=original
    def test_image_pin_refuses_write_rename_and_hard_links(self):
        with tempfile.TemporaryDirectory(prefix='nf-identity-') as folder:
            image=Path(folder)/'fixture.exe';shutil.copy2(smoke.BUILD/'nf_window_host.exe',image)
            with identity.pin_image(image,dll=False):
                with self.assertRaises(OSError):image.open('r+b')
                with self.assertRaises(OSError):image.rename(image.with_name('moved.exe'))
            moved=image.rename(image.with_name('moved.exe'))
            with moved.open('r+b'):pass
            __import__('os').link(moved,image)
            with self.assertRaises(identity.IdentityError):
                with identity.pin_image(image,dll=False):pass
    def test_invalid_image_kind_and_bit_count_are_refused(self):
        with tempfile.TemporaryDirectory(prefix='nf-identity-') as folder:
            image=Path(folder)/'fixture.exe';shutil.copy2(smoke.BUILD/'nf_window_host.exe',image)
            with self.assertRaises(identity.IdentityError):
                with identity.pin_image(image,dll=True):pass
            data=bytearray(image.read_bytes());offset=int.from_bytes(data[60:64],'little');data[offset+4:offset+6]=b'\x4c\x01';image.write_bytes(data)
            with self.assertRaises(identity.IdentityError):
                with identity.pin_image(image,dll=False):pass
    def test_target_exit_is_not_a_live_identity(self):
        with smoke.Fixture() as f, identity.bind_fixture(f.info,f.child,f.build) as binding:
            smoke.u.PostMessageW(f.info['window'],0x10,0,0);f.child.wait(timeout=5)
            with self.assertRaises(identity.IdentityError):binding.verify()
    def test_shipped_transport_revalidates_before_each_command(self):
        with smoke.Fixture() as f:
            transport=smoke.FixtureTransport(f)
            with mock.patch.object(f.binding,'verify',side_effect=identity.IdentityError('fixture drift')):
                with self.assertRaises(smoke.ControlError):transport.send(1)
                self.assertEqual(f.control.request_id,0)
                self.assertEqual(f.control.pending,0)
    def test_rejected_work_keeps_the_original_stop_path_available(self):
        with smoke.Fixture() as f:
            transport=smoke.FixtureTransport(f);session=smoke.Session(transport,f.info['tid'])
            session.start();smoke._await(session,'active')
            original=f.binding.verify
            def drift(require_window=True):
                if require_window:raise identity.IdentityError('fixture window drift')
                return original(require_window=False)
            with mock.patch.object(f.binding,'verify',side_effect=drift):
                with self.assertRaises(smoke.ControlError):session.work()
                self.assertFalse(session.poll()['pending'])
                self.assertEqual(f.control.request_id,1)
                session.stop()
            smoke._await(session,'closed')
            self.assertTrue(session.cleanup_verified)
    def test_binding_handles_are_released_after_repeated_capture(self):
        smoke.prototype(smoke.k,'GetProcessHandleCount',smoke.w.BOOL,smoke.w.HANDLE,smoke.c.POINTER(smoke.w.DWORD))
        def count():
            value=smoke.w.DWORD();self.assertTrue(smoke.k.GetProcessHandleCount(smoke.k.GetCurrentProcess(),smoke.c.byref(value)));return value.value
        with smoke.Fixture() as f:
            before=count()
            for _ in range(32):
                with identity.bind_fixture(f.info,f.child,f.build) as binding:binding.verify()
            self.assertEqual(count(),before)

if __name__=='__main__':
    smoke.BUILD=Path(sys.argv[1]).resolve();sys.argv=[sys.argv[0],*sys.argv[2:]];unittest.main()
