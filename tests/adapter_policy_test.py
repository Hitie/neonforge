"""Original executable and synthetic metadata checks; no game installation access."""
import copy
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
import adapter_policy as policy
BUILD=Path(sys.argv[1]).resolve()
sys.argv=[sys.argv[0],*sys.argv[2:]]

class PolicyTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='nf-policy-')
        self.root=Path(self.temp.name)
        self.image=self.root/'original.exe';shutil.copy2(BUILD/'nf_window_host.exe',self.image)
        self.metadata=self.root/'original-metadata.json'
        self.metadata.write_bytes(b'{"format":1,"symbols":[{"name":"original.fixture","value":1}]}')
        self.baseline=json.loads((ROOT/'adapters/steam-2.5-26161058.json').read_text())
        self.baseline['executable_sha256']=hashlib.sha256(self.image.read_bytes()).hexdigest()
        self.baseline['address_metadata_sha256']=hashlib.sha256(self.metadata.read_bytes()).hexdigest()
        self.path=self.root/'baseline.json';self.save()
    def save(self):self.path.write_text(json.dumps(self.baseline))
    def tearDown(self):self.temp.cleanup()
    def test_matching_identity_never_authorizes_activation(self):
        report=policy.check(self.path,self.image,self.metadata)
        self.assertEqual(report['status'],'identity_match')
        self.assertFalse(report['activation_authorized'])
        self.assertFalse(report['engine_adapter_ready'])
        self.assertFalse(report['game_tested'])
        self.assertEqual(report['unverified_requirements'],['core_abi','engine_lifecycle','engine_thread','rtti','call_signatures'])
        self.assertEqual(report,policy.check(self.path,self.image,self.metadata))
    def test_readiness_claims_are_rejected_before_observing_files(self):
        for field in ['engine_adapter_ready','game_tested']:
            with self.subTest(field=field):
                value=copy.deepcopy(self.baseline);value[field]=True
                self.path.write_text(json.dumps(value))
                with mock.patch.object(policy,'observe',side_effect=AssertionError('must not inspect')):
                    with self.assertRaises(policy.PolicyError):policy.check(self.path,self.image,self.metadata)
    def test_duplicate_unknown_fields_and_nonfinite_values_are_rejected(self):
        raw=json.dumps(self.baseline)
        for document in [raw[:-1]+',"format":1}',raw[:-1]+',"address":123}',raw.replace('false','NaN',1),raw.replace('false','Infinity',1)]:
            with self.subTest(document=document[:20]),self.assertRaises(policy.PolicyError):policy.parse(document.encode())
    def test_invalid_field_shapes_and_bounds(self):
        for field,value in [('format',True),('format',2),('game','Other'),('platform','linux'),
                            ('steam_build_id','01'),('steam_build_id','9'*32),('product_version','2.05'),
                            ('executable_sha256','A'*64),('address_metadata_sha256','0'*63),
                            ('status',''),('status','private\npath'),('status','x'*257),('status','\ud800'),
                            ('engine_adapter_ready',0),('game_tested','false')]:
            with self.subTest(field=field,value=str(value)[:20]):
                data=copy.deepcopy(self.baseline);data[field]=value
                with self.assertRaises(policy.PolicyError):policy.parse(json.dumps(data).encode())
    def test_changed_inputs_only_report_identity_mismatch(self):
        self.metadata.write_bytes(b'changed original metadata')
        report=policy.check(self.path,self.image,self.metadata)
        self.assertEqual(report['status'],'identity_mismatch')
        self.assertEqual(report['reasons'],['metadata_hash_mismatch'])
        self.assertFalse(report['activation_authorized'])
        with self.image.open('ab') as stream:stream.write(b'original extension')
        report=policy.check(self.path,self.image,self.metadata)
        self.assertEqual(report['reasons'],['executable_hash_mismatch','metadata_hash_mismatch'])
    def test_invalid_pe_and_hard_links_are_refused(self):
        self.image.write_bytes(b'original non-PE data')
        with self.assertRaises(policy.PolicyError):policy.check(self.path,self.image,self.metadata)
        shutil.copy2(BUILD/'nf_window_host.exe',self.image)
        __import__('os').link(self.metadata,self.root/'alias')
        with self.assertRaises(policy.PolicyError):policy.check(self.path,self.image,self.metadata)
    def test_missing_executable_flag_is_refused(self):
        data=bytearray(self.image.read_bytes());offset=int.from_bytes(data[60:64],'little')+22
        flags=int.from_bytes(data[offset:offset+2],'little')&~2;data[offset:offset+2]=flags.to_bytes(2,'little')
        self.image.write_bytes(data)
        with self.assertRaises(policy.PolicyError):policy.check(self.path,self.image,self.metadata)
    def test_both_input_files_remain_pinned_during_observation(self):
        original=policy._digest;checks=[]
        def digest(stream,before):
            for path in [self.image,self.metadata]:
                with self.assertRaises(OSError):path.open('r+b')
                checks.append(path.name)
            return original(stream,before)
        with mock.patch.object(policy,'_digest',side_effect=digest):
            self.assertEqual(policy.check(self.path,self.image,self.metadata)['status'],'identity_match')
        self.assertEqual(len(checks),4)
    def test_link_added_during_observation_is_not_accepted(self):
        original=policy._digest;attempted=[];created=[]
        def digest(stream,before):
            value=original(stream,before)
            if not attempted:
                attempted.append(True)
                try:__import__('os').link(self.metadata,self.root/'added-link');created.append(True)
                except OSError:pass
            return value
        with mock.patch.object(policy,'_digest',side_effect=digest):
            try:policy.check(self.path,self.image,self.metadata)
            except policy.PolicyError:self.assertTrue(created)
            else:self.assertFalse(created,'an added link was accepted')
    def test_dll_empty_metadata_and_missing_fields_are_not_valid_baselines(self):
        shutil.copy2(BUILD/'NeonForge.Core.dll',self.image)
        with self.assertRaises(policy.PolicyError):policy.check(self.path,self.image,self.metadata)
        shutil.copy2(BUILD/'nf_window_host.exe',self.image);self.metadata.write_bytes(b'')
        with self.assertRaises(policy.PolicyError):policy.check(self.path,self.image,self.metadata)
        for key in self.baseline:
            data=copy.deepcopy(self.baseline);del data[key]
            with self.subTest(key=key),self.assertRaises(policy.PolicyError):policy.parse(json.dumps(data).encode())
    def test_descriptor_parser_is_bounded_and_utf8_only(self):
        for raw in [b'\xff',b'\xef\xbb\xbf'+json.dumps(self.baseline).encode(),b' '*16385,
                    b'['*2000+b'0'+b']'*2000,b'{}',b'null',b'[]']:
            with self.subTest(size=len(raw)),self.assertRaises(policy.PolicyError):policy.parse(raw)
    def test_cli_exit_codes_and_reports_do_not_expose_paths_or_status(self):
        def run():return subprocess.run([sys.executable,str(ROOT/'tools/adapter_policy.py'),str(self.path),'--image',str(self.image),'--metadata',str(self.metadata)],capture_output=True,timeout=10)
        self.baseline['status']='private-marker-do-not-print';self.save()
        result=run();self.assertEqual(result.returncode,0,result.stderr)
        report=json.loads(result.stdout)
        self.assertFalse(report['activation_authorized'])
        self.assertNotIn(str(self.root).encode(),result.stdout+result.stderr)
        self.assertNotIn(b'private-marker',result.stdout+result.stderr)
        self.metadata.write_bytes(b'mismatch');result=run();self.assertEqual(result.returncode,2)
        self.baseline['game_tested']=True;self.save();result=run();self.assertEqual(result.returncode,1)
        self.assertEqual(json.loads(result.stdout)['status'],'invalid')
        self.assertFalse(json.loads(result.stdout)['activation_authorized'])

if __name__=='__main__':unittest.main()
