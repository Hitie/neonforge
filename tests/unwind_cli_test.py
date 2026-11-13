"""Original synthetic unwind data and Windows lookup of original SDK metadata only."""
import ctypes
from ctypes import wintypes
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

BUILD=Path(sys.argv[1]).resolve()
sys.argv=sys.argv[:1]

def original_unwind():
    b=bytearray(0x800)
    def w16(at,n):struct.pack_into('<H',b,at,n)
    def w32(at,n):struct.pack_into('<I',b,at,n)
    w16(0,0x5a4d);w32(60,0x80);w32(0x80,0x4550)
    w16(0x84,0x8664);w16(0x86,2);w16(0x94,240);w16(0x96,0x2022)
    o=0x98;s=o+240
    w16(o,0x20b);w32(o+32,4096);w32(o+36,512);w32(o+56,0x3000);w32(o+60,512);w32(o+108,16)
    w32(o+136,0x2000);w32(o+140,24)
    for at,va,vs,raw,pos,flags in ((s,0x1000,0x200,0x200,0x200,0x60000020),(s+40,0x2000,0x400,0x400,0x400,0x40000040)):
        for delta,value in ((8,vs),(12,va),(16,raw),(20,pos),(36,flags)):w32(at+delta,value)
    for at,triple in ((0x400,(0x1000,0x1020,0x2040)),(0x40c,(0x1040,0x1060,0x2050))):struct.pack_into('<III',b,at,*triple)
    # Primary: allocate32 bytes; exception+termination handler at an original declared code RVA.
    b[0x440:0x448]=bytes((0x19,4,1,0,4,0x32,0,0));w32(0x448,0x1080)
    # Chained secondary has no local operations and refers to the first record.
    b[0x450:0x454]=bytes((0x21,0,0,0));struct.pack_into('<III',b,0x454,0x1000,0x1020,0x2040)
    return bytes(b)

class UnwindTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='nf-unwind-');self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name);self.image=self.root/'original.dll';self.image.write_bytes(original_unwind())
    def run_tool(self,*args,code=0,image=None):
        run=subprocess.run([str(BUILD/'nf_image.exe'),'unwind',str(image or self.image),*map(str,args)],capture_output=True,timeout=30)
        self.assertEqual(run.returncode,code,run.stdout+run.stderr);self.assertEqual(run.stderr,b'')
        value=json.loads(run.stdout)
        for field in ('activation_authorized','engine_adapter_ready','game_tested'):self.assertIs(value[field],False)
        text=json.dumps(value)
        for omitted in (str(self.root),str(BUILD),'image_base','timestamp','handler_data'):self.assertNotIn(omitted,text)
        return value
    def test_owned_primary_and_chain_metadata_are_reported(self):
        report=self.run_tool('--rva','4176')
        self.assertEqual(report['status'],'static_unwind_metadata')
        self.assertEqual((report['function_count'],report['unwind_info_count'],report['chained_functions']),('2','2','1'))
        item=report['function']
        self.assertEqual((item['begin_rva'],item['end_rva'],item['chain_depth']),('4160','4192','1'))
        self.assertEqual((item['primary_begin_rva'],item['primary_end_rva']),('4096','4128'))
        self.assertTrue(item['exception_handler']);self.assertTrue(item['termination_handler'])
        self.assertEqual(report['file_sha256'],hashlib.sha256(self.image.read_bytes()).hexdigest())
    def test_queries_use_half_open_ranges_and_do_not_infer_leaf_functions(self):
        self.assertTrue(self.run_tool('--rva','4096')['found'])
        self.assertTrue(self.run_tool('--rva','4127')['found'])
        for rva in ('4128','4159','4192','0','4294967295'):
            self.assertFalse(self.run_tool('--rva',rva,code=2)['found'])
    def test_absent_directory_is_explicit(self):
        b=bytearray(self.image.read_bytes());struct.pack_into('<II',b,0x98+136,0,0);self.image.write_bytes(b)
        report=self.run_tool();self.assertEqual(report['status'],'unwind_absent');self.assertEqual(report['function_count'],'0')
        self.assertFalse(self.run_tool('--rva','4096',code=2)['found'])
    def test_bad_directory_order_code_ranges_and_metadata_are_refused(self):
        for at,value in ((0x98+140,25),(0x40c,0x1010),(0x404,0x1000),(0x408,0x2041),(0x408,0x2000),(0x448,0x2100)):
            with self.subTest(at=at,value=value):
                b=bytearray(original_unwind());struct.pack_into('<I',b,at,value);self.image.write_bytes(b)
                self.run_tool(code=1)
    def test_unknown_version_bad_opcode_and_chained_cycles_are_refused(self):
        for at,value in ((0x440,2),(0x445,6),(0x440,0x39),(0x455,0x20)):
            with self.subTest(at=at):
                b=bytearray(original_unwind());b[at]=value;self.image.write_bytes(b);self.run_tool(code=1)
        b=bytearray(original_unwind());struct.pack_into('<I',b,0x45c,0x2050);self.image.write_bytes(b)
        self.assertEqual(self.run_tool(code=1)['error'],'unwind_chain_cycle')
    def test_invalid_arguments_precede_file_open(self):
        for args in (('--unknown','1'),('--rva','01'),('--rva','-1'),('--rva','4294967296'),('--rva',)):
            self.assertEqual(self.run_tool(*args,image=self.root/'missing.dll',code=1)['error'],'image_arguments')
    def test_original_core_matches_windows_function_lookup_without_invocation(self):
        kernel=ctypes.WinDLL('kernel32',use_last_error=True)
        kernel.LoadLibraryExW.argtypes=[wintypes.LPCWSTR,wintypes.HANDLE,wintypes.DWORD];kernel.LoadLibraryExW.restype=wintypes.HMODULE
        kernel.FreeLibrary.argtypes=[wintypes.HMODULE];kernel.FreeLibrary.restype=wintypes.BOOL
        kernel.GetProcAddress.argtypes=[wintypes.HMODULE,ctypes.c_char_p];kernel.GetProcAddress.restype=ctypes.c_void_p
        class RuntimeFunction(ctypes.Structure):_fields_=[('begin',wintypes.DWORD),('end',wintypes.DWORD),('unwind',wintypes.DWORD)]
        kernel.RtlLookupFunctionEntry.argtypes=[ctypes.c_uint64,ctypes.POINTER(ctypes.c_uint64),ctypes.c_void_p]
        kernel.RtlLookupFunctionEntry.restype=ctypes.POINTER(RuntimeFunction)
        image=BUILD/'NeonForge.Core.dll';module=kernel.LoadLibraryExW(str(image),None,0x1100);self.assertTrue(module)
        try:
            for name in (b'nf_get_api',b'nf_get_jobs_api',b'nf_get_typed_api',b'nf_get_session_api'):
                address=kernel.GetProcAddress(module,name);self.assertTrue(address)
                base=ctypes.c_uint64();entry=kernel.RtlLookupFunctionEntry(address,ctypes.byref(base),None)
                self.assertTrue(entry);self.assertEqual(base.value,module)
                report=self.run_tool('--rva',address-module,image=image)
                found=report['function'];actual=entry.contents
                self.assertEqual((int(found['begin_rva']),int(found['end_rva']),int(found['unwind_rva'])),(actual.begin,actual.end,actual.unwind))
        finally:self.assertTrue(kernel.FreeLibrary(module))

if __name__=='__main__':unittest.main()
