"""Pinned identities for the original spawned Windows fixture; no PID attach interface."""
from contextlib import contextmanager, ExitStack
import ctypes as c
from ctypes import wintypes as w
from dataclasses import dataclass, field
import hashlib
import msvcrt
from pathlib import Path
import struct
import windows_files as files

class IdentityError(RuntimeError):
    pass

def require(condition, message):
    if not condition: raise IdentityError(message)

k=c.WinDLL('kernel32',use_last_error=True)
a=c.WinDLL('advapi32',use_last_error=True)
u=c.WinDLL('user32',use_last_error=True)
def _api(dll,name,result,*args):
    fn=getattr(dll,name);fn.restype=result;fn.argtypes=list(args);return fn
_api(k,'GetCurrentProcess',w.HANDLE)
_api(k,'CloseHandle',w.BOOL,w.HANDLE)
_api(k,'DuplicateHandle',w.BOOL,w.HANDLE,w.HANDLE,w.HANDLE,c.POINTER(w.HANDLE),w.DWORD,w.BOOL,w.DWORD)
_api(k,'OpenThread',w.HANDLE,w.DWORD,w.BOOL,w.DWORD)
for name in ['GetProcessId','GetThreadId','GetProcessIdOfThread']:_api(k,name,w.DWORD,w.HANDLE)
_api(k,'WaitForSingleObject',w.DWORD,w.HANDLE,w.DWORD)
for name in ['GetProcessTimes','GetThreadTimes']:
    _api(k,name,w.BOOL,w.HANDLE,*([c.POINTER(w.FILETIME)]*4))
_api(k,'QueryFullProcessImageNameW',w.BOOL,w.HANDLE,w.DWORD,w.LPWSTR,c.POINTER(w.DWORD))
_api(u,'GetWindowThreadProcessId',w.DWORD,w.HWND,c.POINTER(w.DWORD))
_api(u,'GetClassNameW',c.c_int,w.HWND,w.LPWSTR,c.c_int)
_api(a,'OpenProcessToken',w.BOOL,w.HANDLE,w.DWORD,c.POINTER(w.HANDLE))
_api(a,'GetTokenInformation',w.BOOL,w.HANDLE,c.c_int,c.c_void_p,w.DWORD,c.POINTER(w.DWORD))
_api(a,'IsValidSid',w.BOOL,c.c_void_p)
_api(a,'GetLengthSid',w.DWORD,c.c_void_p)

def _close(handle):require(k.CloseHandle(handle),'identity handle release failed')
def _started(fn,handle):
    times=[w.FILETIME() for _ in range(4)]
    require(fn(handle,*(c.byref(t) for t in times)),'creation identity unavailable')
    return times[0].dwLowDateTime | times[0].dwHighDateTime<<32

@dataclass(frozen=True)
class Security:
    sid: bytes=field(repr=False)
    integrity: int
    session: int

def _token_data(token,kind):
    size=w.DWORD()
    a.GetTokenInformation(token,kind,None,0,c.byref(size))
    require(0<size.value<=65536,'token information size refused')
    buf=c.create_string_buffer(size.value)
    require(a.GetTokenInformation(token,kind,buf,len(buf),c.byref(size)),'token information unavailable')
    require(size.value<=len(buf),'token information changed')
    return buf,size.value

def _sid(buf,size):
    require(size>=c.sizeof(c.c_void_p),'token SID missing')
    address=c.cast(buf,c.POINTER(c.c_void_p))[0]
    base=c.addressof(buf)
    require(address is not None and base<=address<base+size,'token SID outside buffer')
    require(a.IsValidSid(address),'invalid token SID')
    length=a.GetLengthSid(address)
    require(8<=length<=68 and address+length<=base+size,'token SID length refused')
    return c.string_at(address,length)

def _security(process):
    token=w.HANDLE()
    require(a.OpenProcessToken(process,8,c.byref(token)),'process token unavailable')
    try:
        sid=_sid(*_token_data(token,1))
        label=_sid(*_token_data(token,25))
        require(label[1]>0 and label[2:8]==b'\0\0\0\0\0\x10','integrity label refused')
        integrity=struct.unpack_from('<I',label,len(label)-4)[0]
        buf,size=_token_data(token,12)
        require(size==4,'token session refused')
        return Security(sid,integrity,struct.unpack_from('<I',buf)[0])
    finally:_close(token)

@dataclass(frozen=True)
class Image:
    path: str=field(repr=False)
    sha256: str
    volume: int=field(repr=False)
    index: int=field(repr=False)
    size: int
    modified: int=field(repr=False)

def _file_info(stream):
    info=files._Info()
    require(files._win.GetFileInformationByHandle(msvcrt.get_osfhandle(stream.fileno()),c.byref(info)),'file identity unavailable')
    require(info.links==1 and not info.attributes&0x410,'file identity kind refused')
    return (info.volume,info.index_low | info.index_high<<32,info.size_low | info.size_high<<32,
            info.modified.dwLowDateTime | info.modified.dwHighDateTime<<32)

class _ImagePin:
    def __init__(self,path,stream,desc):self.path,self.stream,self.descriptor=path,stream,desc
    def verify(self):
        require(not self.stream.closed,'image pin already closed')
        require(_file_info(self.stream)==(self.descriptor.volume,self.descriptor.index,self.descriptor.size,self.descriptor.modified),'pinned image changed')

@contextmanager
def pin_image(path,dll):
    try:
        path=files.absolute(path)
        with files.anchor(path.parent),files._stream(path,0x80000000,1,3,'rb') as stream:
            before=_file_info(stream)
            require(64<=before[2]<=512*1024*1024,'image size refused')
            resolved=c.create_unicode_buffer(32768)
            length=files._win.GetFinalPathNameByHandleW(msvcrt.get_osfhandle(stream.fileno()),resolved,len(resolved),0)
            require(0<length<len(resolved) and resolved.value.startswith('\\\\?\\') and
                    files.ordinal_equal(resolved.value[4:],str(path)),'image path identity differs')
            dos=stream.read(64)
            offset=struct.unpack_from('<i',dos,60)[0]
            require(dos[:2]==b'MZ' and 64<=offset<=before[2]-26,'DOS image refused')
            stream.seek(offset);pe=stream.read(26)
            optional=struct.unpack_from('<H',pe,20)[0]
            flags=struct.unpack_from('<H',pe,22)[0]
            require(pe[:4]==b'PE\0\0' and struct.unpack_from('<H',pe,4)[0]==0x8664 and
                    112<=optional<=4096 and offset+24+optional<=before[2] and
                    struct.unpack_from('<H',pe,24)[0]==0x20b and bool(flags&0x2000)==dll,'x64 image kind refused')
            stream.seek(0);digest=hashlib.sha256();total=0
            while block:=stream.read(65536):
                total+=len(block);require(total<=before[2],'image grew while hashing');digest.update(block)
            require(total==before[2] and before==_file_info(stream),'image changed while hashing')
            desc=Image(str(path),digest.hexdigest(),*before)
            yield _ImagePin(path,stream,desc)
    except (OSError,ValueError,struct.error,files.FileError) as error:
        raise IdentityError('checked image unavailable') from error

@dataclass(frozen=True)
class FixtureIdentity:
    pid: int=field(repr=False)
    tid: int=field(repr=False)
    window: int=field(repr=False)
    process_started: int=field(repr=False)
    thread_started: int=field(repr=False)
    security: Security=field(repr=False)
    image: Image
    core: Image

def _window(pid,tid,window):
    actual_pid=w.DWORD();actual_tid=u.GetWindowThreadProcessId(window,c.byref(actual_pid));cls=c.create_unicode_buffer(128)
    require(actual_pid.value==pid and actual_tid==tid and u.GetClassNameW(window,cls,len(cls)) and
            cls.value=='NeonForge.WindowSmoke.Host','window identity differs')

class Binding:
    def __init__(self):
        self.process=self.thread=None
        self.closed=False
        self._stack=ExitStack()
    def __enter__(self):return self
    def __exit__(self,*args):self.close()
    def close(self):
        if self.closed:return
        if self.thread:_close(self.thread);self.thread=None
        if self.process:_close(self.process);self.process=None
        self._stack.close();self.closed=True
    def exited(self):
        require(not self.closed,'binding already closed')
        state=k.WaitForSingleObject(self.process,0)
        require(state in (0,258),'process liveness unavailable')
        return state==0
    def verify(self,require_window=True):
        require(not self.exited(),'target process exited')
        desc=self.descriptor
        require(k.GetProcessId(self.process)==desc.pid and _started(k.GetProcessTimes,self.process)==desc.process_started,'process identity differs')
        require(k.WaitForSingleObject(self.thread,0)==258 and k.GetThreadId(self.thread)==desc.tid and
                k.GetProcessIdOfThread(self.thread)==desc.pid and _started(k.GetThreadTimes,self.thread)==desc.thread_started,'thread identity differs')
        require(_security(self.process)==desc.security==_security(k.GetCurrentProcess()),'security context differs')
        path=c.create_unicode_buffer(32768);size=w.DWORD(len(path))
        require(k.QueryFullProcessImageNameW(self.process,0,path,c.byref(size)) and
                files.ordinal_equal(path.value,desc.image.path),'process image path differs')
        self._image.verify();self._core.verify()
        require(self._image.descriptor==desc.image and self._core.descriptor==desc.core,'file descriptor differs')
        if require_window:
            _window(desc.pid,desc.tid,desc.window)

def bind_fixture(info,child,build):
    binding=Binding()
    try:
        require(type(info) is dict and set(info)=={'pid','tid','window'},'fixture record refused')
        for name,limit in [('pid',1<<32),('tid',1<<32),('window',1<<64)]:
            require(type(info[name]) is int and 0<info[name]<limit,'fixture identity refused')
        require(child.pid==info['pid'] and child.poll() is None,'spawned fixture differs')
        require(k.GetProcessId(child._handle)==info['pid'],'spawned process handle differs')
        _window(info['pid'],info['tid'],info['window'])
        process=w.HANDLE()
        require(k.DuplicateHandle(k.GetCurrentProcess(),child._handle,k.GetCurrentProcess(),c.byref(process),0x101000,False,0),'process binding unavailable')
        binding.process=process.value
        binding.thread=k.OpenThread(0x100800,False,info['tid'])
        require(binding.thread,'thread binding unavailable')
        binding._image=binding._stack.enter_context(pin_image(Path(build)/'nf_window_host.exe',dll=False))
        binding._core=binding._stack.enter_context(pin_image(Path(build)/'NeonForge.Core.dll',dll=True))
        binding.descriptor=FixtureIdentity(info['pid'],info['tid'],info['window'],
            _started(k.GetProcessTimes,binding.process),_started(k.GetThreadTimes,binding.thread),
            _security(binding.process),binding._image.descriptor,binding._core.descriptor)
        binding.verify()
        return binding
    except BaseException:
        binding.close()
        raise
