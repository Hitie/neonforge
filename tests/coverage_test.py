"""Trace narrow standalone foundations without claiming engine qualification."""
import copy
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
module_path=ROOT/'tools/capability_coverage.py'
assert module_path.exists(), 'Offline capability coverage checker is not implemented'
sys.path.insert(0,str(ROOT/'tools'))
spec=importlib.util.spec_from_file_location('nf_coverage',module_path)
coverage=importlib.util.module_from_spec(spec);spec.loader.exec_module(coverage)


class CoverageTests(unittest.TestCase):
    def setUp(self):
        self.document=json.loads((ROOT/'schemas/offline-coverage.json').read_text(encoding='utf-8'))

    def test_complete_map_reports_foundations_separately_from_engine(self):
        result=coverage.create_report(ROOT)
        self.assertEqual(result['capability_count'],95)
        self.assertEqual(sum(result['offline_foundations'].values()),95)
        self.assertEqual(result['engine_qualified'],0)
        self.assertIs(result['integration_ready'],False)
        self.assertTrue(all(item['integration_state']=='unqualified' for item in result['capabilities']))
        self.assertNotIn(str(ROOT),json.dumps(result))
        self.assertTrue(result['checks']['ledger_matches'])

    def test_duplicate_missing_and_unknown_ids_are_rejected(self):
        for change in ('duplicate','missing','unknown'):
            document=copy.deepcopy(self.document)
            if change=='duplicate':document['capabilities'].append(document['capabilities'][0])
            elif change=='missing':document['capabilities'].pop()
            else:document['capabilities'][0]['id']='UNKNOWN-01'
            with self.assertRaises(coverage.CoverageError):coverage.validate(ROOT,document)

    def test_game_claim_and_changed_acceptance_cannot_pass(self):
        for change in ('game','state','acceptance','title'):
            document=copy.deepcopy(self.document)
            if change=='game':document['engine_qualified']=True
            elif change=='state':document['capabilities'][0]['integration']['state']='qualified'
            elif change=='acceptance':document['capabilities'][0]['integration']['acceptance']='Different scenario'
            else:document['capabilities'][0]['title']='Different capability'
            with self.assertRaises(coverage.CoverageError):coverage.validate(ROOT,document)

    def test_unknown_tests_and_unsafe_or_missing_paths_are_rejected(self):
        for path in ('../outside.cpp','.maintenance/private.cpp','AGENTS.md','src/missing.cpp','C:/private.cpp'):
            document=copy.deepcopy(self.document)
            document['capabilities'][0]['offline']['sources']=[path]
            with self.assertRaises(coverage.CoverageError):coverage.validate(ROOT,document)
        document=copy.deepcopy(self.document)
        document['capabilities'][0]['offline']['tests']=['unknown_test']
        with self.assertRaises(coverage.CoverageError):coverage.validate(ROOT,document)

    def test_invalid_states_shapes_and_duplicate_references_are_rejected(self):
        for change in ('state','shape','duplicate','scope','pending','empty'):
            document=copy.deepcopy(self.document);item=document['capabilities'][0]['offline']
            if change=='state':item['state']='complete'
            elif change=='shape':item['extra']=True
            elif change=='duplicate':item['tests']*=2
            elif change=='scope':item['scope']=''
            elif change=='pending':item['state']='pending'
            else:item['tests']=[]
            with self.assertRaises(coverage.CoverageError):coverage.validate(ROOT,document)

    def test_cli_returns_bounded_local_report(self):
        run=subprocess.run([sys.executable,str(module_path),'--source',str(ROOT)],capture_output=True,timeout=30)
        self.assertEqual(run.returncode,0,run.stderr)
        self.assertEqual(json.loads(run.stdout)['engine_qualified'],0)
        self.assertNotIn(str(ROOT).encode(),run.stdout+run.stderr)
        self.assertLess(len(run.stdout),131072)

    def test_malformed_duplicate_and_oversized_documents_fail_closed(self):
        for raw in (b'{"format":1,"format":1}', b'{', b'null', b' '*1048577,
                    b'{"format":1,"scope":"offline-foundations","engine_qualified":false,"capabilities":[],"extra":NaN}'):
            with tempfile.TemporaryDirectory(prefix='nf-coverage-') as temp:
                root=Path(temp);(root/'schemas').mkdir();(root/'schemas/offline-coverage.json').write_bytes(raw)
                with self.assertRaises(coverage.CoverageError):coverage.create_report(root)


if __name__=='__main__':unittest.main()
