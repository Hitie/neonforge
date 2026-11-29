"""Own one attachment request stream without terminating its target process.

Transport contract: exited() returns bool; send(command) returns a positive int64
request sequence; wake(sequence) and barrier() return bool. read() returns the
fixed numeric snapshot below, or None for a sample changed during collection.
release(process_exited=False) returns None/True only after its resources have
been released. Other results or exceptions retain controller responsibility.
The transport enforces one pending request and validates its target identity.
"""
from dataclasses import dataclass
import math
import time


class ControlError(RuntimeError):
    pass

class RequestRefused(ControlError):
    """Transport preflight refused the command before writing or posting it."""
    pass


@dataclass(frozen=True)
class _Pending:
    command: int
    sequence: int | None
    deadline: float


_PHASE = {1: 'starting', 2: 'working', 3: 'stopping'}
_FIELDS = {'pending', 'completed_id', 'state', 'error', 'core_loaded', 'runtime_alive',
           'owned', 'owner_tid', 'callbacks', 'answer'}


def _snapshot(value):
    if type(value) is not dict or set(value) != _FIELDS:
        return False
    if any(type(v) is not int for v in value.values()):
        return False
    return (value['pending'] in (0, 1, 2) and value['state'] in (-2, -1, 0, 1, 3, 4) and
            0 <= value['completed_id'] < 1 << 63 and 0 <= value['error'] <= 0x7fffffff and
            value['core_loaded'] in (0, 1) and value['runtime_alive'] in (0, 1) and
            0 <= value['owned'] <= 1048576 and 0 <= value['owner_tid'] < 1 << 32 and
            0 <= value['callbacks'] < 1 << 63 and -(1 << 63) <= value['answer'] < 1 << 63)


class Session:
    def __init__(self, transport, owner_tid, timeout=5, clock=time.monotonic):
        if type(owner_tid) is not int or not 0 < owner_tid < 1 << 32:
            raise ControlError('invalid owner')
        if type(timeout) not in (int, float) or not math.isfinite(timeout) or not 0 < timeout <= 60:
            raise ControlError('invalid timeout')
        self.transport, self.owner_tid, self.timeout, self.clock = transport, owner_tid, timeout, clock
        self.state, self.reason = 'new', 'none'
        self.pending = None
        self.callbacks = self.retries = 0
        self.cleanup_verified = False
        self._terminal = self._barrier_done = False

    def _report(self):
        return dict(state=self.state, reason=self.reason, pending=self.pending is not None,
                    cleanup_verified=self.cleanup_verified, callbacks=self.callbacks)

    def _retain(self, reason):
        self.state, self.reason = 'retained', reason
        return self._report()

    def _send(self, command):
        if self.pending is not None or self._terminal:
            raise ControlError('request or cleanup still pending')
        if self.state in ('closed', 'exited'):
            raise ControlError('control already released')
        self.pending = _Pending(command, None, self.clock() + self.timeout)
        self.retries = 0
        self.state = _PHASE[command]
        try:
            sequence = self.transport.send(command)
            if type(sequence) is not int or not 0 < sequence < 1 << 63:
                raise ControlError('invalid sequence')
            self.pending = _Pending(command, sequence, self.clock() + self.timeout)
        except RequestRefused:
            self.pending = None
            self._retain('target-refused')
            raise
        except Exception as error:
            self._retain('send-unknown')
            raise ControlError('request outcome unknown; control retained') from error

    def start(self):
        if self.state != 'new':
            raise ControlError('attachment already attempted')
        self._send(1)

    def work(self):
        if self.state != 'active':
            raise ControlError('runtime not confirmed active')
        self._send(2)

    def stop(self):
        if self.state not in ('active', 'retained'):
            raise ControlError('stop unavailable')
        if self._terminal:
            return self._finish_close()
        self._send(3)

    def retry_pending(self):
        pending = self.pending
        if pending is None or pending.sequence is None or self.retries >= 3:
            raise ControlError('pending wake unavailable')
        self.retries += 1
        try:
            if self.transport.wake(pending.sequence) is not True:
                raise ControlError('wake was not posted')
        except Exception as error:
            self._retain('wake-unknown')
            raise ControlError('wake outcome unknown; control retained') from error
        self.pending = _Pending(pending.command, pending.sequence, self.clock() + self.timeout)
        self.state, self.reason = _PHASE[pending.command], 'none'

    def _finish_close(self):
        try:
            if not self._barrier_done:
                if self.transport.barrier() is not True:
                    return self._retain('barrier-pending')
                self._barrier_done = True
            released = self.transport.release()
            if released is not None and released is not True:
                return self._retain('release-incomplete')
        except Exception:
            return self._retain('release-incomplete')
        self.state, self.reason, self.cleanup_verified = 'closed', 'none', True
        return self._report()

    def _active(self, data):
        return (data['state'] == 1 and not data['error'] and data['core_loaded'] == 1 and
                data['runtime_alive'] == 1 and data['owned'] == 2 and
                data['owner_tid'] == self.owner_tid)

    def poll(self):
        if self.state in ('closed', 'exited'):
            return self._report()
        if self._terminal and self._barrier_done:
            return self._finish_close()
        try:
            exited = self.transport.exited()
        except Exception:
            return self._retain('process-status-unknown')
        if type(exited) is not bool:
            return self._retain('process-status-unknown')
        if exited:
            try:
                released = self.transport.release(process_exited=True)
                if released is not None and released is not True:
                    return self._retain('exit-release-incomplete')
            except Exception:
                return self._retain('exit-release-incomplete')
            self.state, self.reason, self.pending = 'exited', 'target-exited', None
            return self._report()
        if self._terminal:
            return self._finish_close()
        try:
            data = self.transport.read()
        except Exception:
            return self._retain('snapshot-unavailable')
        if data is None:
            if self.pending is None or self.clock() >= self.pending.deadline:
                return self._retain('snapshot-unstable')
            return self._report()
        if not _snapshot(data):
            return self._retain('invalid-snapshot')
        pending = self.pending
        if pending is None:
            if self.state == 'active' and (not self._active(data) or data['callbacks'] != self.callbacks):
                return self._retain('active-state-changed')
            return self._report()
        if data['pending']:
            if self.clock() >= pending.deadline:
                return self._retain('deadline')
            return self._report()
        if pending.sequence is None or data['completed_id'] != pending.sequence:
            return self._retain('sequence-mismatch')
        self.pending = None
        if data['state'] == -2:
            return self._retain('target-retained')
        if data['state'] in (-1, 3, 4):
            if any(data[key] for key in ('core_loaded', 'runtime_alive', 'owned')):
                return self._retain('ownership-not-zero')
            self._terminal = True
            return self._finish_close()
        if not self._active(data):
            return self._retain('runtime-unconfirmed')
        if pending.command == 1:
            if data['answer'] != 42 or data['callbacks'] != 0:
                return self._retain('startup-result-differs')
        elif pending.command == 2:
            if data['callbacks'] != self.callbacks + 1:
                return self._retain('callback-result-differs')
        else:
            return self._retain('stop-not-confirmed')
        self.callbacks = data['callbacks']
        self.state, self.reason = 'active', 'none'
        return self._report()
