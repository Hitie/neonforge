"""Owned package-file transactions and process-interruption recovery on Windows."""
from contextlib import contextmanager
import hashlib
import json
from pathlib import Path
import re
import uuid
import windows_files as files

FILE_LIMIT = 256 * 1048576
TOTAL_LIMIT = 1024 * 1048576
TARGET_LIMIT = 10002
ID = re.compile(r'[a-z][a-z0-9-]*(?:\.[a-z][a-z0-9-]*)+')
PROFILE = re.compile(r'[a-z][a-z0-9-]{0,47}')
HEX = re.compile(r'[0-9a-f]{32}')
SHA = re.compile(r'[0-9a-f]{64}')


class TransactionError(RuntimeError):
    pass


def _fault(stage):
    pass


def _pairs(items):
    result = {}
    for key, value in items:
        if key in result: raise TransactionError('duplicate transaction key')
        result[key] = value
    return result


def _decode(raw):
    try:
        return json.loads(raw, object_pairs_hook=_pairs,
                          parse_constant=lambda _: (_ for _ in ()).throw(TransactionError('nonfinite metadata')))
    except (ValueError, UnicodeError, RecursionError) as error:
        raise TransactionError('invalid transaction metadata') from error


def _encode(value):
    return (json.dumps(value, sort_keys=True, separators=(',', ':'), allow_nan=False)+'\n').encode()


def _digest(data):
    return None if data is None else hashlib.sha256(data).hexdigest()


def _fields(value, keys):
    if not isinstance(value, dict) or set(value) != set(keys):
        raise TransactionError('invalid transaction fields')


def _profile(name):
    if not isinstance(name, str) or not PROFILE.fullmatch(name):
        raise TransactionError('invalid profile name')
    return name


def _relative(name):
    if not isinstance(name, str) or not name or len(name) > 1000 or '\\' in name:
        raise TransactionError('invalid managed target')
    parts = name.split('/')
    for p in parts:
        if not p or p in ('.', '..') or p.endswith((' ', '.')) or any(ord(c)<32 or c in ':<>"|?*' for c in p):
            raise TransactionError('unsafe managed target')
        if p.split('.')[0].rstrip(' ').upper() in {'CON','PRN','AUX','NUL','CONIN$','CONOUT$'} or re.fullmatch(r'(COM|LPT)[1-9\u00b9\u00b2\u00b3](?:\..*)?', p, re.I):
            raise TransactionError('reserved managed target')
    if parts[0] != 'neonforge': raise TransactionError('target outside managed namespace')
    if parts == ['neonforge', 'active-profile.json']: return name
    index = 1
    if len(parts) >= 4 and parts[1] == 'profiles':
        _profile(parts[2])
        if parts[2] == 'default': raise TransactionError('default profile has a legacy location')
        if len(parts) == 4 and parts[3] == 'profile.json': return name
        index = 3
    if len(parts) >= index+3 and parts[index] == 'mods' and len(parts[index+1]) <= 128 and ID.fullmatch(parts[index+1]):
        return name
    if len(parts) == index+2 and parts[index] == 'receipts' and parts[index+1].endswith('.json') and len(parts[index+1][:-5])<=128 and ID.fullmatch(parts[index+1][:-5]):
        return name
    raise TransactionError('target is not an owned payload, receipt or profile marker')


class Manager:
    def __init__(self, root):
        self.root = files.absolute(root)
        self.base = self.root / 'neonforge'
        self.transactions = self.base / '.transactions'
        self.store = None
        self.recovered = 0

    def _mkdir(self, path):
        path = files.absolute(path)
        parts = path.relative_to(self.root).parts
        current = self.root
        for part in parts:
            with files.anchor(current):
                current /= part
                current.mkdir(exist_ok=True)
            with files.anchor(current): pass

    def _read(self, path):
        try: return files.read(path, FILE_LIMIT)
        except FileNotFoundError: return None

    def _save(self, parent, target, data, prefix):
        with files.anchor(parent):
            pending = parent / ('.pending' if parent != self.base else '.manager-init-'+uuid.uuid4().hex)
            with files.staged(pending, data, _fault, prefix) as source:
                files.move(source, target, replace=False)

    def _owner(self):
        marker = self.base / '.manager.json'
        try: raw = files.read(marker, 4096)
        except FileNotFoundError:
            if self.transactions.exists():
                with files.anchor(self.transactions):
                    if any(self.transactions.iterdir()):
                        raise TransactionError('legacy or unrecognized transactions require manual review')
            owner = {'format':1, 'kind':'neonforge.package-store', 'id':uuid.uuid4().hex}
            self._save(self.base, marker, _encode(owner), 'owner')
            raw = files.read(marker, 4096)
        owner = _decode(raw)
        _fields(owner, ('format','kind','id'))
        if type(owner['format']) is not int or owner['format']!=1 or owner['kind']!='neonforge.package-store' or not isinstance(owner['id'], str) or not HEX.fullmatch(owner['id']):
            raise TransactionError('unrecognized package-store marker')
        self.store = owner['id']

    @contextmanager
    def locked(self):
        try:
            with files.anchor(self.root):
                self._mkdir(self.base)
                with files.anchor(self.base):
                    lock = self.base / '.manager.lock'
                    try:
                        if files.read(lock, 64): raise TransactionError('legacy lock requires manual review')
                    except FileNotFoundError: pass
                    with files.exclusive(lock):
                        self._owner()
                        self._mkdir(self.transactions)
                        with files.anchor(self.transactions):
                            for tx in sorted(self.transactions.iterdir()):
                                self._recover(tx)
                                self.recovered += 1
                            yield self
        except (OSError, files.FileError) as error:
            raise TransactionError('checked package filesystem operation failed') from error

    def _path(self, name):
        return files.absolute(self.root / self._relative(name))

    def _relative(self, name):
        return _relative(name)

    def _terminal(self, tx, journal_hash, outcome):
        done = {'format':1, 'kind':'neonforge.package-terminal','store':self.store,
                'id':tx.name[3:],'journal':journal_hash,'outcome':outcome}
        self._save(tx, tx/'done.json', _encode(done), 'terminal')

    def _check_terminal(self, tx, raw, journal):
        if len(raw)>4096: raise TransactionError('terminal marker byte limit exceeded')
        done = _decode(raw)
        _fields(done, ('format','kind','store','id','journal','outcome'))
        if type(done['format']) is not int or done['format']!=1 or done['kind']!='neonforge.package-terminal' or done['store']!=self.store or done['id']!=tx.name[3:] or done['outcome'] not in ('committed','rolled-back') or not isinstance(done['journal'],str) or not SHA.fullmatch(done['journal']):
            raise TransactionError('invalid package terminal marker')
        if journal is not None and _digest(journal)!=done['journal']:
            raise TransactionError('terminal journal identity mismatch')

    def _journal(self, tx, raw):
        if len(raw)>4*1048576: raise TransactionError('journal byte limit exceeded')
        j = _decode(raw)
        _fields(j, ('format','kind','store','id','entries'))
        if type(j['format']) is not int or j['format']!=2 or j['kind']!='neonforge.package-transaction' or j['store']!=self.store or j['id']!=tx.name[3:] or not isinstance(j['entries'],list) or not 1<=len(j['entries'])<=TARGET_LIMIT:
            raise TransactionError('invalid package journal')
        seen = set()
        for entry in j['entries']:
            _fields(entry, ('path','before','after'))
            self._path(entry['path'])
            key = entry['path'].casefold()
            if key in seen: raise TransactionError('duplicate transaction target')
            seen.add(key)
            for digest in (entry['before'],entry['after']):
                if digest is not None and (not isinstance(digest,str) or not SHA.fullmatch(digest)):
                    raise TransactionError('invalid transaction image digest')
            if entry['before']==entry['after']: raise TransactionError('unchanged transaction target')
        for name in seen:
            parts=name.split('/')
            if any('/'.join(parts[:i]) in seen for i in range(1,len(parts))):
                raise TransactionError('overlapping transaction targets')
        return j

    def _image(self, tx, index, kind, digest):
        if digest is None: return None
        raw = self._read(tx / (kind+'-'+str(index)))
        if raw is None or _digest(raw)!=digest: raise TransactionError('transaction image is missing or damaged')
        return raw

    def _held(self, tx, index, entry):
        data = self._read(tx / ('held-'+str(index)))
        if data is not None and _digest(data) not in (entry['before'],entry['after']):
            raise TransactionError('unrecognized vacated file')
        return data

    def _replace(self, tx, index, entry, rollback=False):
        target = self._path(entry['path'])
        source_digest = entry['after'] if rollback else entry['before']
        destination_digest = entry['before'] if rollback else entry['after']
        destination_kind = 'before' if rollback else 'after'
        phase = 'rollback' if rollback else 'apply'
        self._mkdir(target.parent)
        with files.anchor(target.parent):
            try:
                with files.pinned_file(target,FILE_LIMIT) as (pinned,current):
                    digest=_digest(current)
                    if digest==destination_digest: return
                    if digest!=source_digest: raise TransactionError('locally changed file blocks recovery/publication')
                    self._held(tx,index,entry)
                    files.remove_reserved(tx/('held-'+str(index)))
                    files.move(pinned,tx/('held-'+str(index)),replace=False)
                    _fault(phase+':vacated:'+str(index))
            except FileNotFoundError:
                if destination_digest is None: return
                if source_digest is not None and self._held(tx,index,entry) is None:
                    raise TransactionError('missing target has no recorded vacated image')
            if destination_digest is not None:
                data=self._image(tx,index,destination_kind,destination_digest)
                self._save(tx,target,data,'publish:'+phase+':'+str(index))
            _fault(phase+':published:'+str(index))

    def _check_names(self, tx):
        paths=list(tx.iterdir())
        if len(paths)>3*TARGET_LIMIT+3: raise TransactionError('transaction file count limit exceeded')
        for path in paths:
            match=re.fullmatch(r'(before|after|held)-([0-9]{1,5})',path.name)
            if path.name not in ('journal.json','done.json','.pending') and (not match or int(match[2])>=TARGET_LIMIT):
                raise TransactionError('unrecognized transaction file retained')
            files.regular_or_missing(path)
        return paths

    def _cleanup(self, tx):
        with files.pinned_directory(tx) as directory:
            paths=self._check_names(tx)
            paths.sort(key=lambda p:(p.name=='done.json',p.name))
            for index,path in enumerate(paths):
                files.remove_reserved(path)
                _fault('cleanup:'+str(index))
            files.discard_directory(directory)

    def _recover(self, tx):
        if not re.fullmatch(r'nf-[0-9a-f]{32}',tx.name):
            raise TransactionError('unrecognized transaction directory retained')
        with files.anchor(tx):
            self._check_names(tx)
            journal=self._read(tx/'journal.json')
            done=self._read(tx/'done.json')
            if done is not None:
                self._check_terminal(tx,done,journal)
            elif journal is not None:
                j=self._journal(tx,journal)
                total=0
                for index,entry in enumerate(j['entries']):
                    for kind in ('before','after'):
                        image=self._image(tx,index,kind,entry[kind])
                        total+=len(image) if image is not None else 0
                        if total>TOTAL_LIMIT: raise TransactionError('transaction image budget exceeded')
                    held=self._held(tx,index,entry)
                    digest=_digest(self._read(self._path(entry['path'])))
                    if digest not in (entry['before'],entry['after']) and not (digest is None and held is not None):
                        raise TransactionError('locally changed target blocks recovery')
                # A killed publisher may have left only this owned scratch file.
                files.remove_reserved(tx/'.pending')
                for index in reversed(range(len(j['entries']))):
                    self._replace(tx,index,j['entries'][index],rollback=True)
                self._terminal(tx,_digest(journal),'rolled-back')
                _fault('rolled-back')
        self._cleanup(tx)

    def apply(self, writes, deletes, expected):
        targets=sorted(set(writes)|set(deletes),key=str)
        if len(targets)>TARGET_LIMIT or set(expected)!=set(targets) or set(writes)&set(deletes):
            raise TransactionError('invalid transaction target set')
        entries=[]
        total=0
        # Before images are rechecked by an exclusive-delete read handle at mutation.
        for target in targets:
            name=self._relative(target.relative_to(self.root).as_posix())
            current=self._read(target)
            if _digest(current)!=expected[target]: raise TransactionError('target changed after ownership planning')
            after=writes.get(target)
            if after is not None and (not isinstance(after,bytes) or len(after)>FILE_LIMIT):
                raise TransactionError('invalid transaction payload')
            if _digest(current)==_digest(after): continue
            total+=(len(current) if current is not None else 0)+(len(after) if after is not None else 0)
            if total>TOTAL_LIMIT: raise TransactionError('transaction image budget exceeded')
            entries.append({'path':name,'before':_digest(current),'after':_digest(after)})
        if not entries: return False
        tx=self.transactions/('nf-'+uuid.uuid4().hex)
        tx.mkdir()
        try:
            with files.anchor(tx):
                for index,entry in enumerate(entries):
                    target=self._path(entry['path'])
                    before=self._read(target)
                    if _digest(before)!=entry['before']: raise TransactionError('target changed during preparation')
                    for kind,data in (('before',before),('after',writes.get(target))):
                        if data is not None:
                            files.create(tx/(kind+'-'+str(index)),data,_fault,'image:'+kind+':'+str(index))
                journal=_encode({'format':2,'kind':'neonforge.package-transaction','store':self.store,
                                 'id':tx.name[3:],'entries':entries})
                if len(journal)>4*1048576: raise TransactionError('journal byte limit exceeded')
                self._save(tx,tx/'journal.json',journal,'journal-write')
                _fault('journal')
                for index,entry in enumerate(entries): self._replace(tx,index,entry)
                self._terminal(tx,_digest(journal),'committed')
                _fault('committed')
            self._cleanup(tx)
            return True
        except Exception as error:
            try: self._recover(tx)
            except Exception as recovery:
                raise TransactionError('operation interrupted; recovery evidence retained') from recovery
            raise TransactionError('package operation failed; recovery completed') from error
