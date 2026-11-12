"""Run the original Windows message-bridge fixture. No external process target is accepted."""
import ctypes as c
from ctypes import wintypes as w
import hashlib
import json
from pathlib import Path
import secrets
import shutil
import subprocess
import argparse
import sys
import tempfile
import time
from window_control import ControlError, RequestRefused, Session
from window_identity import IdentityError, bind_fixture

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / 'runtime' if (ROOT / 'runtime').is_dir() else ROOT / 'build/Release'

class SmokeError(RuntimeError):
    pass

def require(condition, message):
    if not condition: raise SmokeError(str(message))

class Config(c.Structure):
    _fields_ = [('magic', w.DWORD), ('version', w.DWORD), ('size', w.DWORD),
                ('pid', w.DWORD), ('tid', w.DWORD), ('controller_pid', w.DWORD),
                ('reserved', w.DWORD), ('cookie', c.c_uint64), ('window', c.c_uint64),
                ('controller_started', c.c_uint64), ('image_hash', c.c_ubyte * 32),
                ('core_hash', c.c_ubyte * 32), ('image_path', c.c_wchar * 1024),
                ('data_root', c.c_wchar * 1024)]

class Control(c.Structure):
    _fields_ = [('config', Config), ('command', w.LONG), ('pending', w.LONG),
                ('state', w.LONG), ('error', w.LONG), ('bootstrap_resident', w.LONG),
                ('core_loaded', w.LONG), ('runtime_alive', w.LONG), ('owned', w.LONG),
                ('owner_tid', w.DWORD), ('core_major', w.DWORD), ('core_minor', w.DWORD),
                ('core_patch', w.DWORD), ('request_id', c.c_int64),
                ('completed_id', c.c_int64), ('callbacks', c.c_int64), ('answer', c.c_int64)]

k = c.WinDLL('kernel32', use_last_error=True)
u = c.WinDLL('user32', use_last_error=True)
a = c.WinDLL('advapi32', use_last_error=True)
def prototype(dll, name, result, *arguments):
    fn = getattr(dll, name)
    fn.restype, fn.argtypes = result, list(arguments)
    return fn
prototype(k, 'CreateFileMappingW', w.HANDLE, w.HANDLE, c.c_void_p, w.DWORD, w.DWORD, w.DWORD, w.LPCWSTR)
prototype(k, 'MapViewOfFile', c.c_void_p, w.HANDLE, w.DWORD, w.DWORD, w.DWORD, c.c_size_t)
prototype(k, 'UnmapViewOfFile', w.BOOL, c.c_void_p)
prototype(k, 'CloseHandle', w.BOOL, w.HANDLE)
prototype(k, 'FreeLibrary', w.BOOL, w.HMODULE)
prototype(k, 'OpenFileMappingW', w.HANDLE, w.DWORD, w.BOOL, w.LPCWSTR)
prototype(k, 'GetCurrentProcess', w.HANDLE)
prototype(k, 'QueryFullProcessImageNameW', w.BOOL, w.HANDLE, w.DWORD, w.LPWSTR, c.POINTER(w.DWORD))
prototype(k, 'GetProcessTimes', w.BOOL, w.HANDLE, c.POINTER(w.FILETIME), c.POINTER(w.FILETIME), c.POINTER(w.FILETIME), c.POINTER(w.FILETIME))
prototype(u, 'SetWindowsHookExW', w.HANDLE, c.c_int, c.c_void_p, w.HINSTANCE, w.DWORD)
prototype(u, 'UnhookWindowsHookEx', w.BOOL, w.HANDLE)
prototype(u, 'RegisterWindowMessageW', w.UINT, w.LPCWSTR)
prototype(u, 'PostThreadMessageW', w.BOOL, w.DWORD, w.UINT, c.c_size_t, c.c_ssize_t)
prototype(u, 'PostMessageW', w.BOOL, w.HWND, w.UINT, c.c_size_t, c.c_ssize_t)
prototype(u, 'SendMessageW', c.c_ssize_t, w.HWND, w.UINT, c.c_size_t, c.c_ssize_t)
prototype(u, 'GetWindowThreadProcessId', w.DWORD, w.HWND, c.POINTER(w.DWORD))
prototype(u, 'GetClassNameW', c.c_int, w.HWND, w.LPWSTR, c.c_int)
prototype(a, 'OpenProcessToken', w.BOOL, w.HANDLE, w.DWORD, c.POINTER(w.HANDLE))
prototype(a, 'GetTokenInformation', w.BOOL, w.HANDLE, c.c_int, c.c_void_p, w.DWORD, c.POINTER(w.DWORD))
prototype(a, 'ConvertSidToStringSidW', w.BOOL, c.c_void_p, c.POINTER(w.LPWSTR))
prototype(a, 'ConvertStringSecurityDescriptorToSecurityDescriptorW', w.BOOL, w.LPCWSTR, w.DWORD, c.POINTER(c.c_void_p), c.POINTER(w.DWORD))
prototype(k, 'LocalFree', c.c_void_p, c.c_void_p)

class SecurityAttributes(c.Structure):
    _fields_ = [('length', w.DWORD), ('descriptor', c.c_void_p), ('inherit', w.BOOL)]

def validate_target(info, child, build):
    require(type(info) is dict and set(info) == {'pid', 'tid', 'window'}, 'invalid fixture record')
    for key, limit in [('pid', 1 << 32), ('tid', 1 << 32), ('window', 1 << 64)]:
        require(type(info[key]) is int and 0 < info[key] < limit, 'invalid fixture identity')
    require(info['pid'] == child.pid and child.poll() is None, 'fixture process differs')
    pid = w.DWORD()
    tid = u.GetWindowThreadProcessId(info['window'], c.byref(pid))
    require(tid and tid == info['tid'] and pid.value == child.pid, 'fixture window/thread differs')
    cls = c.create_unicode_buffer(128)
    require(u.GetClassNameW(info['window'], cls, len(cls)) and cls.value == 'NeonForge.WindowSmoke.Host',
            'fixture window class differs')
    path = c.create_unicode_buffer(32768)
    length = w.DWORD(len(path))
    require(k.QueryFullProcessImageNameW(child._handle, 0, path, c.byref(length)), 'fixture image unavailable')
    require(Path(path.value).resolve() == (build / 'nf_window_host.exe').resolve(), 'fixture image differs')

def image_digest(path):
    require(0 < path.stat().st_size <= 512 * 1024 * 1024, 'image size exceeds limit')
    digest = hashlib.sha256()
    total = 0
    with path.open('rb') as stream:
        while True:
            block = stream.read(65536)
            if not block: break
            total += len(block)
            require(total <= 512 * 1024 * 1024, 'image size changed beyond limit')
            digest.update(block)
    return digest.digest()

def wait_for(predicate, timeout=5):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if predicate(): return
        time.sleep(.01)
    raise SmokeError('bounded fixture wait expired')

def descriptor():
    token = w.HANDLE()
    require(a.OpenProcessToken(k.GetCurrentProcess(), 8, c.byref(token)), 'window bridge check failed')
    try:
        needed = w.DWORD()
        a.GetTokenInformation(token, 1, None, 0, c.byref(needed))
        data = c.create_string_buffer(needed.value)
        require(a.GetTokenInformation(token, 1, data, len(data), c.byref(needed)), 'window bridge check failed')
        sid = c.cast(data, c.POINTER(c.c_void_p))[0]
        string = w.LPWSTR()
        require(a.ConvertSidToStringSidW(sid, c.byref(string)), 'window bridge check failed')
        try: sddl = f'O:{string.value}D:P(A;;GA;;;{string.value})'
        finally: k.LocalFree(c.cast(string, c.c_void_p))
        result = c.c_void_p()
        require(a.ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, 1, c.byref(result), None), 'window bridge check failed')
        return result
    finally: k.CloseHandle(token)

class Fixture:
    def __init__(self, core=None, runtime=None, scratch_parent=None):
        require(c.sizeof(c.c_void_p) == 8 and c.sizeof(c.c_wchar) == 2 and
                c.sizeof(Config) == 4216 and c.sizeof(Control) == 4296, 'Windows x64 protocol required')
        self.folder = tempfile.TemporaryDirectory(prefix='neonforge-window-', dir=scratch_parent)
        self.scratch = Path(self.folder.name)
        self.scratch_parent = self.scratch.parent.resolve()
        self.child = None
        self.mapping = self.view = self.hook = 0
        self.control = None
        self.info = None
        self.dll = None
        self.binding = None
        self.build = Path(runtime).resolve() if runtime else BUILD
        if core:
            self.build = self.scratch / 'runtime'
            self.build.mkdir()
            for name in ['nf_window_host.exe', 'NeonForge.Window.dll']:
                shutil.copy2(BUILD / name, self.build / name)
            shutil.copy2(core, self.build / 'NeonForge.Core.dll')
    def __enter__(self):
        try:
            ready = self.scratch / 'ready.json'
            self.child = subprocess.Popen([str(self.build / 'nf_window_host.exe'), str(ready)],
                                          creationflags=subprocess.CREATE_NO_WINDOW)
            wait_for(lambda: ready.exists() and ready.stat().st_size > 0)
            info = json.loads(ready.read_text())
            validate_target(info, self.child, self.build)
            self.info = info
            self.attach_control()
            return self
        except BaseException:
            self.__exit__(*sys.exc_info())
            raise
    def attach_control(self):
        require(not self.mapping and not self.hook, 'existing control must be released')
        validate_target(self.info, self.child, self.build)
        require(self.binding is None, 'existing identity binding must be released')
        self.binding = bind_fixture(self.info, self.child, self.build)
        self.open_mapping()
        if self.dll is None:
            self.dll = c.WinDLL(str(self.build / 'NeonForge.Window.dll'), use_last_error=True)
        self.message = u.RegisterWindowMessageW('NeonForge.WindowBridge.v2')
        require(self.message, 'control message unavailable')
        self.hook = u.SetWindowsHookExW(3, c.cast(self.dll.nf_window_hook, c.c_void_p), self.dll._handle, self.info['tid'])
        require(self.hook, c.get_last_error())
    def open_mapping(self, length=None):
        security = descriptor()
        attributes = SecurityAttributes(c.sizeof(SecurityAttributes), security, False)
        try:
            c.set_last_error(0)
            self.mapping = k.CreateFileMappingW(w.HANDLE(-1), c.byref(attributes), 4, 0, length or c.sizeof(Control),
                                               'Local\\NeonForge.WindowBridge.' + str(self.child.pid))
            require(self.mapping and c.get_last_error() != 183, 'mapping collision')
        finally: k.LocalFree(security)
        self.view = k.MapViewOfFile(self.mapping, 0xf001f, 0, 0, length or c.sizeof(Control))
        require(self.view, 'window bridge check failed')
        if length: return
        self.control = Control.from_address(self.view)
        cfg = self.control.config
        cfg.magic, cfg.version, cfg.size = 0x4e465750, 2, c.sizeof(Control)
        cfg.pid, cfg.tid, cfg.window = self.info['pid'], self.info['tid'], self.info['window']
        cfg.controller_pid, cfg.cookie = __import__('os').getpid(), secrets.randbits(63) + 1
        times = [w.FILETIME() for _ in range(4)]
        require(k.GetProcessTimes(k.GetCurrentProcess(), *(c.byref(x) for x in times)), 'window bridge check failed')
        cfg.controller_started = times[0].dwLowDateTime | times[0].dwHighDateTime << 32
        cfg.image_path = str(self.build / 'nf_window_host.exe')
        cfg.data_root = str(self.scratch / 'data')
        cfg.image_hash[:] = bytes.fromhex(self.binding.descriptor.image.sha256)
        cfg.core_hash[:] = bytes.fromhex(self.binding.descriptor.core.sha256)
    def close_mapping(self):
        if self.view:
            require(k.UnmapViewOfFile(self.view), 'window bridge check failed')
            self.view = 0
        self.control = None
        if self.mapping:
            require(k.CloseHandle(self.mapping), 'window bridge check failed')
            self.mapping = 0
    def request(self, command, *, cookie=None, sequence=None, wait=True):
        ctl = self.control
        require(not ctl.pending, 'single pending command contract')
        require(0 <= ctl.request_id < (1 << 63) - 1, 'request sequence exhausted')
        ctl.command, ctl.error = command, 0
        ctl.request_id += 1
        ctl.pending = 1
        require(u.PostThreadMessageW(self.info['tid'], self.message, cookie or ctl.config.cookie,
                                   ctl.request_id if sequence is None else sequence), 'window bridge check failed')
        if wait:
            wait_for(lambda: not ctl.pending)
            require(ctl.completed_id == ctl.request_id, 'completion sequence')
            if ctl.state in (-1, 3, 4):
                # A window-thread barrier confirms the terminal callback has returned.
                response = c.c_size_t()
                require(u.SendMessageTimeoutW(self.info['window'], 0x8000 + 13, 0, 0, 3, 5000,
                                              c.byref(response)), 'terminal callback barrier failed')
    def stopped(self, state=3):
        ctl = self.control
        require(ctl.state == state, (ctl.state, ctl.error))
        require(ctl.core_loaded == ctl.runtime_alive == ctl.owned == 0, 'window bridge check failed')
    def __exit__(self, *args):
        if self.hook: u.UnhookWindowsHookEx(self.hook)
        if self.info and self.child.poll() is None:
            pid = w.DWORD()
            u.GetWindowThreadProcessId(self.info['window'], c.byref(pid))
            if pid.value == self.child.pid: u.PostMessageW(self.info['window'], 0x10, 0, 0)
        graceful = True
        if self.child:
            try: self.child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                graceful = False
                self.child.terminate()
                self.child.wait(timeout=5)
        self.close_mapping()
        if self.binding is not None:
            self.binding.close()
            self.binding = None
        if self.dll:
            require(k.FreeLibrary(self.dll._handle), 'window bridge check failed')
            self.dll = None
        require(self.scratch.resolve().parent == self.scratch_parent, 'window bridge check failed')
        self.folder.cleanup()
        if not args or args[0] is None:
            require(graceful and self.child is not None and self.child.returncode == 0,
                    'fixture did not exit cleanly')

prototype(u, 'SendMessageTimeoutW', c.c_ssize_t, w.HWND, w.UINT, c.c_size_t, c.c_ssize_t,
          w.UINT, w.UINT, c.POINTER(c.c_size_t))

class FixtureTransport:
    def __init__(self, fixture):
        require(fixture.mapping and fixture.hook and fixture.control is not None, 'fixture control unavailable')
        self.fixture, self.released, self.last = fixture, False, None
    def exited(self):
        return self.fixture.binding.exited()
    def send(self, command):
        require(not self.released and command in (1, 2, 3), 'control command unavailable')
        try:
            self.fixture.binding.verify(require_window=command != 3)
        except IdentityError as error:
            raise RequestRefused('target preflight refused') from error
        self.fixture.request(command, wait=False)
        return self.fixture.control.request_id
    def wake(self, sequence):
        require(not self.released, 'control already released')
        ctl = self.fixture.control
        self.fixture.binding.verify(require_window=ctl.command != 3)
        require(sequence == ctl.request_id, 'wake sequence differs')
        return bool(u.PostThreadMessageW(self.fixture.info['tid'], self.fixture.message,
                                        ctl.config.cookie, sequence))
    def read(self):
        require(not self.released, 'control already released')
        self.fixture.binding.verify(require_window=False)
        ctl = self.fixture.control
        before = (ctl.pending, ctl.completed_id)
        data = {name: getattr(ctl, name) for name in ('pending', 'completed_id', 'state', 'error',
                'core_loaded', 'runtime_alive', 'owned', 'owner_tid', 'callbacks', 'answer')}
        if before != (ctl.pending, ctl.completed_id) or before != (data['pending'], data['completed_id']):
            return None
        self.last = dict(data, bootstrap_resident=ctl.bootstrap_resident,
                         core_version=f'{ctl.core_major}.{ctl.core_minor}.{ctl.core_patch}')
        return data
    def barrier(self):
        self.fixture.binding.verify()
        value = c.c_size_t()
        return bool(u.SendMessageTimeoutW(self.fixture.info['window'], 0, 0, 0, 3, 1000, c.byref(value)))
    def release(self, process_exited=False):
        if self.released: return
        if not process_exited:
            require(self.last is not None and self.last['state'] in (-1, 3, 4) and
                    not any(self.last[key] for key in ('core_loaded', 'runtime_alive', 'owned')),
                    'Core cleanup not confirmed')
        if self.fixture.hook:
            unhooked = u.UnhookWindowsHookEx(self.fixture.hook)
            require(unhooked or process_exited, 'hook release failed')
            self.fixture.hook = 0
        self.fixture.close_mapping()
        if self.fixture.binding is not None:
            self.fixture.binding.close()
            self.fixture.binding = None
        self.released = True

def _await(session, expected):
    def ready():
        state = session.poll()['state']
        require(state == expected or state not in ('retained', 'closed', 'exited'), 'controller could not finish')
        return state == expected
    wait_for(ready)

def run(runtime, cycles=3):
    require(type(cycles) is int and 1 <= cycles <= 100, 'cycles must be between 1 and 100')
    with Fixture(runtime=runtime) as fixture:
        for cycle in range(cycles):
            if cycle: fixture.attach_control()
            transport = FixtureTransport(fixture)
            session = Session(transport, fixture.info['tid'])
            session.start(); _await(session, 'active')
            for _ in range(8):
                session.work(); _await(session, 'active')
            session.stop(); _await(session, 'closed')
            require(session.cleanup_verified and session.callbacks == 8, 'controller cleanup/work differs')
            last = transport.last
            require(last['bootstrap_resident'] == 1, 'bootstrap residency differs')
        return {'format': 1, 'kind': 'window-message-smoke', 'cycles': cycles,
                'same_owner_thread': True, 'core_version': last['core_version'],
                'answer': last['answer'], 'callbacks_per_cycle': session.callbacks,
                'core_cleanup_verified': True, 'bootstrap_resident_until_exit': True,
                'game_tested': False}

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--runtime', type=Path, default=BUILD)
    parser.add_argument('--cycles', type=int, default=3)
    args = parser.parse_args()
    try:
        print(json.dumps(run(args.runtime, args.cycles), sort_keys=True))
        return 0
    except (SmokeError, IdentityError, ControlError, OSError, ValueError, subprocess.SubprocessError):
        print('NEONFORGE: window smoke failed; no external process was targeted.', file=sys.stderr)
        return 1

if __name__ == '__main__': raise SystemExit(main())

