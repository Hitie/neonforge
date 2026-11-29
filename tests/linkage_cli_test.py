"""Independent original PE import/relocation fixtures; never loads dependencies."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

BUILD=Path(sys.argv[1]).resolve();sys.argv=sys.argv[:1]

def original_linkage():
    b=bytearray(0xa00)
    def u16(at,n):struct.pack_into('<H',b,at,n)
    def u32(at,n):struct.pack_into('<I',b,at,n)
    def u64(at,n):struct.pack_into('<Q',b,at,n)
    def text(at,s):b[at:at+len(s)+1]=s.encode()+b'\0'
    u16(0,0x5a4d);u32(60,0x80);u32(0x80,0x4550)
    u16(0x84,0x8664);u16(0x86,3);u16(0x94,240);u16(0x96,0x2022)
    o=0x98;s=o+240;u16(o,0x20b);u32(o+32,4096);u32(o+36,512)
    u32(o+56,0x4000);u32(o+60,512);u32(o+108,16)
    for index,rva,size in ((1,0x2000,40),(5,0x2100,12),(12,0x3000,24)):
        u32(o+112+index*8,rva);u32(o+116+index*8,size)
    for at,va,vs,raw,pos,flags in ((s,0x1000,512,512,0x200,0x60000020),
                                 (s+40,0x2000,0x400,0x400,0x400,0x40000040),
                                 (s+80,0x3000,512,512,0x800,0xc0000040)):
        for delta,value in ((8,vs),(12,va),(16,raw),(20,pos),(36,flags)):u32(at+delta,value)
    u32(0x400,0x2040);u32(0x40c,0x2080);u32(0x410,0x3000)
    u64(0x440,0x20a0);u64(0x448,0x800000000000002a)
    u64(0x800,0x20a0);u64(0x808,0x800000000000002a)
    text(0x480,'ORIGINAL.dll');u16(0x4a0,7);text(0x4a2,'original_entry')
    u32(0x500,0x3000);u32(0x504,12);u16(0x508,0xa100)
    u64(0x900,0x140001000)
    return bytes(b)

def independent_counts(b):
    pe=struct.unpack_from('<I',b,60)[0];o=pe+24
    ns=struct.unpack_from('<H',b,pe+6)[0];so=o+struct.unpack_from('<H',b,pe+20)[0]
    sections=[struct.unpack_from('<IIII',b,so+40*i+8) for i in range(ns)]
    def off(rva):
        for vs,va,raw,pos in sections:
            if va<=rva<va+min(vs or raw,raw):return pos+rva-va
        raise AssertionError('original metadata is not file backed')
    dirs=[struct.unpack_from('<II',b,o+112+8*i) for i in range(16)]
    modules=imports=named=ordinal=relocs=blocks=padding=0
    if dirs[1][0]:
        p=off(dirs[1][0])
        while any(struct.unpack_from('<IIIII',b,p)):
            lookup,stamp,chain,name,iat=struct.unpack_from('<IIIII',b,p);modules+=1
            self_offset=off(lookup or iat)
            while (value:=struct.unpack_from('<Q',b,self_offset)[0]):
                imports+=1;ordinal+=bool(value>>63);named+=not bool(value>>63);self_offset+=8
            p+=20
    if dirs[5][0]:
        p=off(dirs[5][0]);end=p+dirs[5][1]
        while p<end:
            page,size=struct.unpack_from('<II',b,p);blocks+=1
            for at in range(p+8,p+size,2):
                kind=struct.unpack_from('<H',b,at)[0]>>12
                if kind==0:padding+=1
                elif kind==10:relocs+=1
                else:raise AssertionError('unexpected original relocation format')
            p+=size
    return modules,imports,named,ordinal,relocs,blocks,padding

class LinkageTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='nf-linkage-');self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name);self.image=self.root/'original.dll';self.image.write_bytes(original_linkage())
    def run_tool(self,*args,code=0,image=None):
        run=subprocess.run([str(BUILD/'nf_image.exe'),'linkage',str(image or self.image),*map(str,args)],capture_output=True,timeout=30)
        self.assertEqual(run.returncode,code,run.stdout+run.stderr);self.assertEqual(run.stderr,b'')
        report=json.loads(run.stdout)
        for key in ('activation_authorized','engine_adapter_ready','game_tested'):self.assertIs(report[key],False)
        for key in ('imports_resolved','relocations_applied'):
            if key in report:self.assertIs(report[key],False)
        for text in (str(self.root),str(BUILD),'ORIGINAL.dll','original_entry','image_base','timestamp'):
            self.assertNotIn(text,json.dumps(report))
        return report
    def test_name_ordinal_and_relocation_summary(self):
        report=self.run_tool()
        self.assertEqual(report['status'],'static_linkage_metadata')
        self.assertEqual(tuple(report[k] for k in ('module_count','import_count','named_imports','ordinal_imports','relocation_count','relocation_blocks','absolute_padding')),('1','2','1','1','1','1','1'))
        self.assertEqual(report['file_sha256'],hashlib.sha256(self.image.read_bytes()).hexdigest())
    def test_queries_cover_half_open_slots_and_targets(self):
        for rva in (0x3000,0x3007):self.assertTrue(self.run_tool('--rva',rva)['import']['by_ordinal'] is False)
        self.assertTrue(self.run_tool('--rva',0x3008)['import']['by_ordinal'])
        self.assertEqual(self.run_tool('--rva',0x3107)['relocation']['type'],'10')
        for rva in (0x3010,0x3108,0x1000,0xffffffff):self.assertFalse(self.run_tool('--rva',rva,code=2)['found'])
    def test_missing_tables_are_explicit(self):
        b=bytearray(original_linkage())
        for index in (1,5,12):struct.pack_into('<II',b,0x98+112+index*8,0,0)
        self.image.write_bytes(b);report=self.run_tool();self.assertEqual(report['status'],'linkage_absent')
        self.assertFalse(self.run_tool('--rva',0x3000,code=2)['found'])
    def test_lookup_fallback_to_iat_is_checked(self):
        b=bytearray(original_linkage());struct.pack_into('<I',b,0x400,0);self.image.write_bytes(b)
        self.assertEqual(self.run_tool()['import_count'],'2')
    def test_bad_thunk_bits_iat_mismatch_and_table_aliases_are_refused(self):
        for at,value in ((0x440,0x800000000001002a),(0x440,0x80000000),(0x800,0x20b0),(0x450,0x20a0),(0x810,0x20a0)):
            with self.subTest(at=at):
                b=bytearray(original_linkage());struct.pack_into('<Q',b,at,value);self.image.write_bytes(b);self.run_tool(code=1)
        b=bytearray(original_linkage());struct.pack_into('<I',b,0x400,0x2000);self.image.write_bytes(b);self.run_tool(code=1)
    def test_bound_delay_and_unsupported_relocations_are_explicit(self):
        for index in (11,13):
            b=bytearray(original_linkage());struct.pack_into('<II',b,0x98+112+index*8,0x2200,32);self.image.write_bytes(b)
            self.assertIn(self.run_tool(code=1)['error'],('linkage_bound_unsupported','linkage_delay_unsupported'))
        b=bytearray(original_linkage());struct.pack_into('<I',b,0x404,1);self.image.write_bytes(b)
        self.assertEqual(self.run_tool(code=1)['error'],'linkage_bound_unsupported')
        b=bytearray(original_linkage());struct.pack_into('<H',b,0x508,0x3100);self.image.write_bytes(b)
        self.assertEqual(self.run_tool(code=1)['error'],'linkage_relocation_type_unsupported')
    def test_relocation_bounds_alignment_overlap_and_stripped_flag_are_checked(self):
        for at,value in ((0x500,0x3001),(0x504,0),(0x504,10),(0x504,0x1000),(0x500,0xfffff000)):
            b=bytearray(original_linkage());struct.pack_into('<I',b,at,value);self.image.write_bytes(b);self.run_tool(code=1)
        b=bytearray(original_linkage());struct.pack_into('<H',b,0x50a,0xa104);self.image.write_bytes(b);self.run_tool(code=1)
        b=bytearray(original_linkage());struct.pack_into('<H',b,0x96,0x2023);self.image.write_bytes(b);self.run_tool(code=1)
    def test_invalid_arguments_precede_open(self):
        for args in (('--rva','01'),('--rva','-1'),('--rva','4294967296'),('--unknown','1'),('--rva',)):
            self.assertEqual(self.run_tool(*args,image=self.root/'missing.dll',code=1)['error'],'image_arguments')
    def test_original_sdk_counts_match_independent_reader(self):
        for name in ('NeonForge.Core.dll','NeonForge.Window.dll','nf_image.exe','nf_example.dll'):
            image=BUILD/name;expected=independent_counts(image.read_bytes());report=self.run_tool(image=image)
            self.assertEqual(tuple(int(report[k]) for k in ('module_count','import_count','named_imports','ordinal_imports','relocation_count','relocation_blocks','absolute_padding')),expected)

if __name__=='__main__':unittest.main()
