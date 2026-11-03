"""Verify that published evidence retains outcomes without machine details."""
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
import xml.etree.ElementTree as ET

ROOT=Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('publication',ROOT/'tools/publication.py')
publication=importlib.util.module_from_spec(spec)
spec.loader.exec_module(publication)

class PublicationTests(unittest.TestCase):
    def test_report_removes_environment_and_recording_time_without_changing_measurements(self):
        source={'schema_version':1,'cases':[{'name':'event.empty','median_ns_per_operation':12.5}],
                'environment':{'processor':'example processor'},'recorded_at_utc':'example time'}
        result=publication.report_summary(source)
        self.assertNotIn('environment',result)
        self.assertNotIn('recorded_at_utc',result)
        self.assertEqual(result['cases'],source['cases'])
        self.assertIn('environment',source)

    def test_report_rejects_unknown_fields_and_embedded_paths(self):
        for report in [{'unknown_field':'value'},{'scope':'C:'+chr(92)+'Users'+chr(92)+'example'+chr(92)+'project'}]:
            with self.assertRaises(ValueError):publication.report_summary(report)

    def test_nested_report_fields_and_string_labels_are_constrained(self):
        for report in [{'cases':[{'hostname':'example-host'}]},
                       {'artifacts':{'output':'example data'}},
                       {'cases':[{'name':'/tmp/example/file'}]},
                       {'comparison':{'cases':[{'name':'event.empty','notes':'example data'}]}}]:
            with self.assertRaises(ValueError):publication.report_summary(report)

    def test_inconsistent_junit_counts_and_suite_failures_are_rejected(self):
        for source in [b'<testsuite tests="1" failures="1"><failure/></testsuite>',
                       b'<testsuite tests="1" failures="1"><testcase name="one"/></testsuite>',
                       b'<testsuite tests="2"><testcase name="one"/></testsuite>']:
            with self.assertRaises(ValueError):publication.test_summary(source)

    def test_partial_mode_preserves_failed_test_evidence_without_benchmarks(self):
        with tempfile.TemporaryDirectory() as temp:
            source=Path(temp)/'input';source.mkdir();output=Path(temp)/'public'
            (source/'test-results.xml').write_bytes(b'<testsuite tests="1" failures="1"><testcase name="one" time="0"><failure>trace</failure></testcase></testsuite>')
            publication.publish_evidence(source,output,allow_partial=True)
            self.assertEqual(ET.fromstring((output/'test-results.xml').read_bytes()).attrib['failures'],'1')

    def test_partial_mode_publishes_valid_test_summary_and_reports_invalid_benchmark(self):
        with tempfile.TemporaryDirectory() as temp:
            source=Path(temp)/'input';source.mkdir();output=Path(temp)/'public'
            (source/'test-results.xml').write_bytes(b'<testsuite tests="1"><testcase name="one" time="0"/></testsuite>')
            (source/'benchmark-results.json').write_text('{')
            with self.assertRaises(ValueError):publication.publish_evidence(source,output,allow_partial=True)
            self.assertTrue((output/'test-results.xml').exists())
            self.assertFalse((output/'benchmark-results.json').exists())

    def test_junit_retains_results_without_hostnames_commands_or_raw_output(self):
        source=b'<testsuite name="source" tests="3" hostname="example-host" timestamp="example-time"><testcase name="one" time="1.25"><system-out>private command</system-out></testcase><testcase name="two" time="0.5"><failure message="private message">private trace</failure></testcase><testcase name="three" time="0"><skipped message="private reason"/></testcase></testsuite>'
        encoded=publication.test_summary(source)
        for value in [b'hostname',b'timestamp',b'private',b'system-out']:
            self.assertNotIn(value,encoded)
        result=ET.fromstring(encoded)
        self.assertEqual(result.attrib['tests'],'3')
        self.assertEqual(result.attrib['failures'],'1')
        self.assertEqual(result.attrib['skipped'],'1')
        self.assertEqual([c.attrib['name'] for c in result],['one','two','three'])

    def test_artifacts_are_staged_before_any_output_and_input_is_preserved(self):
        with tempfile.TemporaryDirectory() as temp:
            source=Path(temp)/'input';source.mkdir();output=Path(temp)/'public'
            (source/'test-results.xml').write_bytes(b'<testsuite><testcase name="one" time="0"/></testsuite>')
            (source/'benchmark-results.json').write_text(json.dumps({'cases':[],'environment':{'machine':'example'}}))
            (source/'script-benchmark-results.json').write_text(json.dumps({'cases':[],'lua':'5.5.1','version':'0.1.3-dev.1','scope':'standalone Lua; no external-framework or game comparison'}))
            publication.publish_evidence(source,output)
            self.assertEqual(len(list(output.iterdir())),3)
            self.assertIn('environment',json.loads((source/'benchmark-results.json').read_text()))
            bad=Path(temp)/'rejected'
            (source/'script-benchmark-results.json').write_text('{')
            with self.assertRaises(ValueError):publication.publish_evidence(source,bad)
            self.assertFalse(bad.exists())

if __name__=='__main__':unittest.main()
