"""Controller ownership tests; only the original fixture process is used."""
from pathlib import Path
import sys
import time
import unittest
from unittest import mock
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import window_smoke as smoke
from window_control import Session, ControlError

class Transport:
    def __init__(self,fixture):
        self.fixture=fixture;self.cookie=None;self.released=False
    def exited(self):return self.fixture.child.poll() is not None
    def send(self,command):
        self.fixture.request(command,cookie=self.cookie,wait=False)
        return self.fixture.control.request_id
    def read(self):
        c=self.fixture.control
        return {name:getattr(c,name) for name in ['pending','completed_id','state','error','core_loaded',
                'runtime_alive','owned','owner_tid','callbacks','answer']}
    def wake(self,sequence):
        c=self.fixture.control
        return bool(smoke.u.PostThreadMessageW(self.fixture.info['tid'],self.fixture.message,c.config.cookie,sequence))
    def barrier(self):
        value=smoke.c.c_size_t()
        return bool(smoke.u.SendMessageTimeoutW(self.fixture.info['window'],0,0,0,3,1000,smoke.c.byref(value)))
    def release(self,process_exited=False):
        if self.fixture.hook:
            smoke.u.UnhookWindowsHookEx(self.fixture.hook);self.fixture.hook=0
        self.fixture.close_mapping();self.released=True

class ControllerTests(unittest.TestCase):
    def test_shipped_runner_uses_one_controller_per_same_host_cycle(self):
        counts=dict(start=0,work=0,stop=0)
        class Counted(Session):
            def start(self):counts['start']+=1;return super().start()
            def work(self):counts['work']+=1;return super().work()
            def stop(self):counts['stop']+=1;return super().stop()
        with mock.patch.object(smoke,'Session',Counted,create=True), mock.patch.object(smoke,'Fixture',wraps=smoke.Fixture) as factory:
            report=smoke.run(smoke.BUILD,cycles=2)
            self.assertEqual(factory.call_count,1)
        self.assertEqual(counts,dict(start=2,work=16,stop=2))
        self.assertTrue(report['core_cleanup_verified'])

    def finish(self,session,expected):
        smoke.wait_for(lambda:session.poll()['state']==expected)
    def test_delayed_ack_retains_control_then_stops_on_owner_thread(self):
        with smoke.Fixture() as fixture:
            transport=Transport(fixture);transport.cookie=fixture.control.config.cookie^1
            session=Session(transport,fixture.info['tid'],timeout=.03)
            session.start();time.sleep(.04)
            self.assertEqual(session.poll()['state'],'retained')
            self.assertFalse(transport.released)
            self.assertTrue(fixture.hook and fixture.mapping)
            with self.assertRaises(ControlError):session.stop()
            transport.cookie=None
            c=fixture.control
            sequence=c.request_id
            session.retry_pending()
            self.assertEqual(c.request_id,sequence)
            self.finish(session,'active')
            session.work();self.finish(session,'active')
            self.assertEqual(session.poll()['callbacks'],1)
            session.stop();self.finish(session,'closed')
            self.assertTrue(transport.released)
            self.assertTrue(session.poll()['cleanup_verified'])
    def test_target_exit_does_not_claim_graceful_cleanup(self):
        with smoke.Fixture() as fixture:
            transport=Transport(fixture)
            session=Session(transport,fixture.info['tid'])
            session.start();self.finish(session,'active')
            # Only this test-created surrogate is closed; Session has no process-termination operation.
            smoke.u.PostMessageW(fixture.info['window'],0x10,0,0)
            fixture.child.wait(timeout=5)
            report=session.poll()
            self.assertEqual(report['state'],'exited')
            self.assertFalse(report['cleanup_verified'])
            self.assertTrue(transport.released)
    def test_retained_target_only_allows_stop_retry(self):
        with smoke.Fixture(core=smoke.BUILD/'nf_window_retained_core.dll') as fixture:
            transport=Transport(fixture)
            session=Session(transport,fixture.info['tid'])
            session.start();self.finish(session,'retained')
            self.assertFalse(transport.released)
            with self.assertRaises(ControlError):session.work()
            session.stop();self.finish(session,'closed')
            self.assertTrue(session.poll()['cleanup_verified'])

class Fake:
    def __init__(self):
        self.sequence=0;self.closed=False;self.dead=False
        self.data=dict(pending=0,completed_id=0,state=0,error=0,core_loaded=0,runtime_alive=0,
                       owned=0,owner_tid=7,callbacks=0,answer=42)
    def exited(self):return self.dead
    def send(self,command):self.sequence+=1;self.data['pending']=1;return self.sequence
    def read(self):return dict(self.data)
    def barrier(self):return True
    def wake(self,sequence):return sequence==self.sequence
    def release(self,process_exited=False):self.closed=True
    def ack(self,**values):
        self.data.update(pending=0,completed_id=self.sequence)
        self.data.update(values)
class ProtocolTests(unittest.TestCase):
    def test_ambiguous_process_status_never_releases_a_live_attachment(self):
        for status in [None,0,1,-1,'exited']:
            with self.subTest(status=status):
                t=Fake();s=Session(t,7);s.start();t.exited=lambda:status
                self.assertEqual(s.poll()['state'],'retained')
                self.assertFalse(t.closed)

    def test_false_release_result_cannot_claim_verified_cleanup(self):
        for result in [False,0,1,[],{}]:
            with self.subTest(result=result):
                t=Fake();s=Session(t,7);s.start();t.ack(state=1,core_loaded=1,runtime_alive=1,owned=2);s.poll()
                s.stop();t.ack(state=3,core_loaded=0,runtime_alive=0,owned=0)
                t.release=lambda **kwargs:result
                self.assertEqual(s.poll()['state'],'retained')
                self.assertFalse(s.poll()['cleanup_verified'])

    def test_unstable_idle_snapshot_blocks_further_work(self):
        t=Fake();s=Session(t,7);s.start();t.ack(state=1,core_loaded=1,runtime_alive=1,owned=2);s.poll()
        t.read=lambda:None
        self.assertEqual(s.poll()['state'],'retained')
        with self.assertRaises(ControlError):s.work()
        self.assertFalse(t.closed)

    def test_malformed_and_torn_snapshots_retain_the_same_pending_request(self):
        for bad in [None,{}, {'pending':0}]:
            with self.subTest(bad=bad):
                t=Fake();s=Session(t,7);s.start()
                t.read=lambda:bad
                self.assertTrue(s.poll()['pending'])
                self.assertFalse(t.closed)
                with self.assertRaises(ControlError):s.stop()
        for key,value in [('pending',True),('pending',3),('state',99),('owned',-1),
                          ('core_loaded',2),('callbacks',-1),('completed_id',1<<63),('owner_tid','bad')]:
            with self.subTest(key=key):
                t=Fake();s=Session(t,7);s.start();t.ack(state=3)
                t.data[key]=value
                self.assertEqual(s.poll()['state'],'retained')
                self.assertFalse(t.closed)

    def test_snapshot_error_cannot_prove_cleanup(self):
        t=Fake();s=Session(t,7);s.start()
        def read():raise OSError('fixture read failure')
        t.read=read
        self.assertEqual(s.poll()['state'],'retained');self.assertFalse(t.closed)
        self.assertFalse(s.poll()['cleanup_verified'])

    def test_partial_release_retries_without_another_runtime_request_or_read(self):
        t=Fake();s=Session(t,7);s.start();t.ack(state=1,core_loaded=1,runtime_alive=1,owned=2);s.poll()
        calls=[]
        def release(process_exited=False):
            calls.append(process_exited)
            if len(calls)==1:raise OSError('fixture partial release')
            t.closed=True
        def unavailable():raise OSError('resource already released')
        t.release=release
        s.stop();t.ack(state=3,core_loaded=0,runtime_alive=0,owned=0)
        self.assertEqual(s.poll()['state'],'retained')
        t.read=t.exited=unavailable
        self.assertEqual(s.poll()['state'],'closed')
        self.assertEqual(t.sequence,2)
        self.assertEqual(len(calls),2)

    def test_incorrect_sequence_never_disconnects_or_sends_overlapping_request(self):
        t=Fake();s=Session(t,7,timeout=.001);s.start()
        t.ack(state=1,core_loaded=1,runtime_alive=1,completed_id=99)
        self.assertEqual(s.poll()['state'],'retained')
        self.assertFalse(t.closed)
        with self.assertRaises(ControlError):s.stop()
    def test_stop_ack_with_owned_resources_retains_transport(self):
        t=Fake();s=Session(t,7);s.start();t.ack(state=1,core_loaded=1,runtime_alive=1,owned=2);s.poll()
        s.stop();t.ack(state=3,core_loaded=0,runtime_alive=0,owned=1)
        self.assertEqual(s.poll()['state'],'retained');self.assertFalse(t.closed)
    def test_wrong_owner_and_bad_work_count_require_stop(self):
        t=Fake();s=Session(t,7);s.start();t.ack(state=1,core_loaded=1,runtime_alive=1,owner_tid=8)
        self.assertEqual(s.poll()['state'],'retained');self.assertFalse(t.closed)
        with self.assertRaises(ControlError):s.work()
        s.stop();t.ack(state=3,core_loaded=0,runtime_alive=0,owned=0)
        self.assertEqual(s.poll()['state'],'closed')
        t=Fake();s=Session(t,7);s.start();t.ack(state=1,core_loaded=1,runtime_alive=1,owned=2);s.poll()
        s.work();t.ack(state=1,core_loaded=1,runtime_alive=1,owned=2,callbacks=2)
        self.assertEqual(s.poll()['state'],'retained');self.assertFalse(t.closed)
    def test_failed_barrier_keeps_transport_for_retry(self):
        t=Fake();s=Session(t,7);s.start();t.ack(state=1,core_loaded=1,runtime_alive=1,owned=2);s.poll()
        t.barrier=lambda:False
        s.stop();t.ack(state=3,core_loaded=0,runtime_alive=0,owned=0)
        self.assertEqual(s.poll()['state'],'retained');self.assertFalse(t.closed)
        t.barrier=lambda:True
        s.stop();t.ack(state=3,core_loaded=0,runtime_alive=0,owned=0)
        self.assertEqual(s.poll()['state'],'closed')
    def test_wake_retries_are_bounded_and_do_not_create_new_requests(self):
        t=Fake();s=Session(t,7);s.start()
        for _ in range(3):s.retry_pending()
        self.assertEqual(t.sequence,1)
        with self.assertRaises(ControlError):s.retry_pending()
        self.assertFalse(t.closed)

if __name__=='__main__':
    smoke.BUILD=Path(sys.argv[1]).resolve()
    sys.argv=[sys.argv[0],*sys.argv[2:]]
    unittest.main()
