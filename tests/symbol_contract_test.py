"""Exact offline byte contracts on independently constructed original PE fixtures."""
import copy
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

BUILD = Path(sys.argv[1]).resolve()
sys.argv = sys.argv[:1]


def original_image():
    b = bytearray(0xa00)
    def u16(at, n): struct.pack_into('<H', b, at, n)
    def u32(at, n): struct.pack_into('<I', b, at, n)
    def text(at, s): b[at:at+len(s)+1] = s.encode('ascii') + b'\0'
    u16(0, 0x5a4d); u32(60, 0x80); u32(0x80, 0x4550)
    u16(0x84, 0x8664); u16(0x86, 3); u16(0x94, 240); u16(0x96, 0x2022)
    o = 0x98; s = o + 240
    u16(o, 0x20b); u32(o+32, 0x1000); u32(o+36, 0x200)
    u32(o+56, 0x4000); u32(o+60, 0x400); u32(o+108, 16)
    u32(o+112, 0x3000); u32(o+116, 0x100)
    for at, va, vs, raw, offset, flags in ((s, 0x1000, 0x180, 0x200, 0x400, 0x60000020),
                                         (s+40, 0x2000, 0x400, 0x200, 0x600, 0xc0000040),
                                         (s+80, 0x3000, 0x200, 0x200, 0x800, 0x40000040)):
        for field, value in ((8, vs), (12, va), (16, raw), (20, offset), (36, flags)): u32(at+field, value)
    for at, value in ((0x80c, 0x3050), (0x810, 1), (0x814, 3), (0x818, 2),
                      (0x81c, 0x3060), (0x820, 0x3070), (0x824, 0x3078),
                      (0x860, 0x1010), (0x864, 0x1020), (0x868, 0x3080),
                      (0x870, 0x30a0), (0x874, 0x30b0)): u32(at, value)
    u16(0x878, 2); u16(0x87a, 0)
    text(0x850, 'original.dll'); text(0x880, 'ORIGINAL.Target')
    text(0x8a0, 'nf_forwarded'); text(0x8b0, 'nf_original')
    b[0x400:0x600] = bytes(range(256)) * 2
    b[0x600:0x800] = bytes(reversed(range(256))) * 2
    return bytes(b)


def requirement(id='original.entry', lookup=None, rva=0x1010, length=16, region='code', payload=None):
    return {'id': id, 'lookup': lookup or {'name': 'nf_original'}, 'expected_rva': str(rva),
            'length': str(length), 'region': region,
            'sha256': hashlib.sha256(bytes(range(16, 32)) if payload is None else payload).hexdigest()}


class ContractTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='nf-contract-')
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.image = self.root/'original.dll'
        self.image.write_bytes(original_image())
        self.path = self.root/'original.json'
        self.contract = {'format': 1, 'scope': 'offline-symbol-contract', 'image_kind': 'dll',
                         'image_sha256': hashlib.sha256(self.image.read_bytes()).hexdigest(),
                         'symbols': [requirement()], 'activation_authorized': False,
                         'engine_adapter_ready': False, 'game_tested': False}

    def check(self, code=0, image=None, raw=None):
        self.path.write_bytes(json.dumps(self.contract).encode() if raw is None else raw)
        run = subprocess.run([str(BUILD/'nf_image.exe'), 'verify', str(image or self.image), str(self.path)],
                             capture_output=True, timeout=20)
        self.assertEqual(run.returncode, code, run.stdout+run.stderr)
        self.assertEqual(run.stderr, b'')
        report = json.loads(run.stdout)
        for key in ('activation_authorized', 'engine_adapter_ready', 'game_tested'):
            self.assertIs(report[key], False)
        encoded = json.dumps(report)
        for omitted in (str(self.root), 'nf_original', 'nf_forwarded', 'original.entry', 'ORIGINAL.Target'):
            self.assertNotIn(omitted, encoded)
        return report

    def test_exact_name_ordinal_and_raw_rva_bind_all_required_spans(self):
        self.contract['symbols'] += [requirement('original.ordinal', {'ordinal': '1'}),
                                     requirement('original.rva', {'rva': '4112'})]
        report = self.check()
        self.assertEqual(report['status'], 'static_contract_match')
        self.assertEqual(report['matched'], '3')
        self.assertEqual(report['requirements'], [{'index': str(i), 'matched': True, 'reason': 'match'} for i in (1, 2, 3)])
        self.assertEqual(report['image_sha256'], hashlib.sha256(original_image()).hexdigest())
        self.assertFalse(report['activation_authorized'])

    def test_image_mismatch_does_not_parse_or_evaluate_untrusted_image(self):
        self.image.write_bytes(b'not a PE file')
        report = self.check(2)
        self.assertEqual(report['status'], 'static_contract_mismatch')
        self.assertFalse(report['image_identity_match'])
        self.assertEqual(report['requirements'], [{'index': '1', 'matched': False, 'reason': 'not_evaluated'}])

    def test_wrong_kind_prevents_requirement_evaluation(self):
        self.contract['image_kind'] = 'exe'
        report = self.check(2)
        self.assertTrue(report['image_identity_match'])
        self.assertEqual(report['reason'], 'image_kind_mismatch')
        self.assertEqual(report['matched'], '0')

    def test_changed_bytes_fail_even_after_updating_whole_image_identity(self):
        b = bytearray(self.image.read_bytes()); b[0x410] ^= 1; self.image.write_bytes(b)
        self.contract['image_sha256'] = hashlib.sha256(b).hexdigest()
        self.assertEqual(self.check(2)['requirements'][0]['reason'], 'span_hash_mismatch')

    def test_named_and_ordinal_exports_must_match_expected_rva(self):
        for lookup in ({'name': 'nf_original'}, {'ordinal': '1'}):
            with self.subTest(lookup=lookup):
                self.contract['symbols'] = [requirement(lookup=lookup, rva=0x1020)]
                self.assertEqual(self.check(2)['requirements'][0]['reason'], 'rva_mismatch')

    def test_forwarded_absent_and_case_changed_exports_are_refused(self):
        for lookup, reason in (({'name': 'nf_forwarded'}, 'forwarded_export'),
                               ({'ordinal': '3'}, 'forwarded_export'),
                               ({'name': 'NF_original'}, 'symbol_absent'), ({'ordinal': '4'}, 'symbol_absent')):
            with self.subTest(lookup=lookup):
                self.contract['symbols'] = [requirement(lookup=lookup)]
                self.assertEqual(self.check(2)['requirements'][0]['reason'], reason)

    def test_zero_fill_mixed_padding_headers_and_overflow_are_not_code(self):
        for rva, length, reason in ((0x2200, 16, 'span_not_file_backed'), (0x21f0, 32, 'span_not_file_backed'),
                                    (0x1180, 1, 'span_invalid'), (0x20, 8, 'region_mismatch'),
                                    (0xffffffff, 2, 'span_invalid'), (0x117f, 2, 'span_invalid')):
            with self.subTest(rva=rva):
                self.contract['symbols'] = [requirement(lookup={'rva': str(rva)}, rva=rva, length=length)]
                self.assertEqual(self.check(2)['requirements'][0]['reason'], reason)

    def test_explicit_data_permissions_and_full_span_hashes(self):
        self.contract['symbols'] = [requirement('original.data', {'rva': '8208'}, 0x2010, 16, 'writable_data', bytes(range(239, 223, -1))),
                                    requirement('original.constant', {'rva': '12544'}, 0x3100, 16, 'read_only_data', bytes(16))]
        self.assertEqual(self.check()['matched'], '2')
        self.contract['symbols'][0]['region'] = 'read_only_data'
        report = self.check(2)
        self.assertEqual(report['requirements'][0]['reason'], 'region_mismatch')
        self.assertEqual(report['requirements'][1]['reason'], 'match')

    def test_writable_executable_span_cannot_satisfy_code(self):
        b = bytearray(self.image.read_bytes()); struct.pack_into('<I', b, 0x98+240+36, 0xe0000020)
        self.image.write_bytes(b); self.contract['image_sha256'] = hashlib.sha256(b).hexdigest()
        self.assertEqual(self.check(2)['requirements'][0]['reason'], 'region_mismatch')

    def test_every_requirement_is_reported_and_none_are_optional(self):
        self.contract['symbols'] += [requirement('original.missing', {'ordinal': '4'}),
                                     requirement('original.rva', {'rva': '4112'})]
        report = self.check(2)
        self.assertEqual(report['matched'], '2')
        self.assertEqual([x['matched'] for x in report['requirements']], [True, False, True])

    def test_descriptor_errors_and_claims_precede_missing_image(self):
        for field, value in (('format', True), ('format', '1'), ('scope', 'other'), ('image_kind', 'any'),
                             ('activation_authorized', True), ('engine_adapter_ready', True), ('game_tested', True),
                             ('image_sha256', 'F'*64), ('symbols', [])):
            with self.subTest(field=field):
                contract = copy.deepcopy(self.contract); contract[field] = value
                report = self.check(1, image=self.root/'missing.dll', raw=json.dumps(contract).encode())
                self.assertIn(report['error'], ('image_contract_invalid', 'image_contract_readiness_refused'))

    def test_unknown_duplicate_fields_and_ambiguous_selectors_are_invalid(self):
        raw = json.dumps(self.contract).encode()
        documents = [raw[:-1]+b',"format":1}', raw[:-1]+b',"private":"ignored"}', b'\xef\xbb\xbf'+raw,
                     raw.replace(b'false', b'NaN', 1), raw.replace(b'"format": 1', b'"format": 1.0')]
        for change in ({'name': 'nf_original', 'ordinal': '1'}, {'name': ''}, {'ordinal': '01'}, {'rva': '0'}, {'rva': '4113'}):
            value=copy.deepcopy(self.contract);value['symbols'][0]['lookup']=change
            documents.append(json.dumps(value).encode())
        value=copy.deepcopy(self.contract);value['symbols']*=2;documents.append(json.dumps(value).encode())
        value=copy.deepcopy(self.contract);value['symbols'].append(requirement('different.id'));documents.append(json.dumps(value).encode())
        value=copy.deepcopy(self.contract);value['symbols'][0]['optional']=True;documents.append(json.dumps(value).encode())
        for document in documents:
            with self.subTest(document=document[:24]):
                self.assertEqual(self.check(1, raw=document)['error'], 'image_contract_invalid')

    def test_fingerprint_is_canonical_and_does_not_echo_identifiers(self):
        first=self.check()
        raw=json.dumps(self.contract, sort_keys=True, separators=(',', ':')).encode()
        second=self.check(raw=raw)
        self.assertEqual(first, second)
        self.contract['symbols'][0]['id']='private.example.identifier'
        third=self.check()
        self.assertNotEqual(first['contract_sha256'], third['contract_sha256'])
        self.assertNotIn('private.example.identifier', json.dumps(third))

    def test_hardlinked_descriptor_is_refused(self):
        self.path.write_text(json.dumps(self.contract)); os.link(self.path, self.root/'linked.json')
        self.assertEqual(self.check(1)['error'], 'image_file_identity')

    def test_matching_hash_with_malformed_pe_is_still_invalid(self):
        self.image.write_bytes(b'malformed PE bytes')
        self.contract['image_sha256']=hashlib.sha256(self.image.read_bytes()).hexdigest()
        self.assertEqual(self.check(1)['error'], 'image_dos_header')

    def test_numeric_hash_identifier_and_name_bounds_are_enforced(self):
        invalid = [('expected_rva', '0'), ('expected_rva', '4294967296'), ('expected_rva', 4112),
                   ('length', '0'), ('length', '65537'), ('length', '01'), ('length', True),
                   ('id', 'a'*97), ('id', 'UPPER'), ('id', 'invalid@id'),
                   ('sha256', 'A'*64), ('sha256', '0'*63), ('region', 'any')]
        for field, value in invalid:
            contract=copy.deepcopy(self.contract);contract['symbols'][0][field]=value
            with self.subTest(field=field, value=value):
                self.assertEqual(self.check(1, raw=json.dumps(contract).encode())['error'], 'image_contract_invalid')
        for name in ('n'*513, 'private\x00example', 'nonascii\u0101'):
            contract=copy.deepcopy(self.contract);contract['symbols'][0]['lookup']={'name':name}
            self.assertEqual(self.check(1, raw=json.dumps(contract).encode())['error'], 'image_contract_invalid')

    def test_maximum_count_is_evaluated_and_next_requirement_is_refused(self):
        self.contract['symbols']=[requirement('a'+str(i), {'rva':str(4096+i)}, 4096+i, 1, 'code', bytes([i])) for i in range(256)]
        raw=json.dumps(self.contract, separators=(',', ':')).encode()
        self.assertLessEqual(len(raw), 65536)
        self.assertEqual(self.check(raw=raw)['matched'], '256')
        self.contract['symbols'].append(requirement('extra', {'ordinal':'1'}))
        self.assertEqual(self.check(1, raw=json.dumps(self.contract, separators=(',', ':')).encode())['error'], 'image_contract_invalid')

    def test_oversized_deep_and_invalid_utf8_descriptors_are_refused(self):
        for raw in (b' '*65537, b'['*65+b'0'+b']'*65, b'\xc0\x80', b'{"format":Infinity}'):
            with self.subTest(length=len(raw)):
                report=self.check(1, image=self.root/'missing.dll', raw=raw)
                self.assertIn(report['error'], ('image_file_identity', 'image_contract_invalid'))

    def test_escaped_duplicate_names_and_ids_are_still_ambiguous(self):
        self.contract['symbols'].append(requirement('other.id', {'name':'alias'}))
        raw=json.dumps(self.contract).replace('"alias"', '"\\u006ef_original"').encode()
        self.assertEqual(self.check(1, raw=raw)['error'], 'image_contract_invalid')
        self.contract['symbols'][1]['lookup']={'ordinal':'1'}
        raw=json.dumps(self.contract).replace('"other.id"', '"original.\\u0065ntry"').encode()
        self.assertEqual(self.check(1, raw=raw)['error'], 'image_contract_invalid')

    def test_image_links_are_refused_even_for_valid_contracts(self):
        os.link(self.image, self.root/'linked.dll')
        self.assertEqual(self.check(1)['error'], 'image_file_identity')


if __name__ == '__main__':
    unittest.main()
