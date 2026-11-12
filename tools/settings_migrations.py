"""Owned per-file settings migrations and restartable process recovery."""
from contextlib import contextmanager
import json
import os
from pathlib import Path
import re
import uuid
import package_transactions as transactions

files=transactions.files
LIMIT=1048576


class MigrationError(RuntimeError):
    pass


def _name(name):
    if not isinstance(name,str) or not name or len(name.encode('utf-8'))>240 or Path(name).name!=name or name in ('.','..') or '/' in name or '\\' in name or '\0' in name:
        raise MigrationError('invalid settings basename')
    return name


def _encode(value):
    return (json.dumps(value,ensure_ascii=False,allow_nan=False,sort_keys=True,separators=(',',':'))+'\n').encode('utf-8')


class _File(transactions.Manager):
    def __init__(self,root,base,name,directory):
        super().__init__(root);self.base=base;self.transactions=base/'.transactions'
        self.name=_name(name);self.directory=directory
        files.absolute(root/self.name)

    def _relative(self,name):
        if name!=self.name:raise transactions.TransactionError('settings transaction targets another file')
        return name

    def _owner(self):
        path=self.base/'.manager.json'
        try:raw=files.read(path,4096)
        except FileNotFoundError:
            if self.transactions.exists():
                with files.anchor(self.transactions):
                    if any(self.transactions.iterdir()):raise MigrationError('missing settings owner; evidence retained')
            self._save(self.base,path,transactions._encode({'format':1,'kind':'neonforge.settings-file',
                'id':uuid.uuid4().hex,'target':self.name,'directory':self.directory}),'settings-owner')
            raw=files.read(path,4096)
        value=transactions._decode(raw);transactions._fields(value,('format','kind','id','target','directory'))
        if type(value['format']) is not int or value['format']!=1 or value['kind']!='neonforge.settings-file' or not isinstance(value['id'],str) or not transactions.HEX.fullmatch(value['id']) or value['target']!=self.name or value['directory']!=self.directory:
            raise MigrationError('invalid settings owner')
        self.store=value['id']


def _registered(root,state,directory):
    result=[];entries=list(state.iterdir())
    if len(entries)>2048:raise MigrationError('settings store count limit')
    for child in entries:
        if child.name in ('LOCK','owner.json'):continue
        if re.fullmatch(r'\.init-[0-9a-f]{32}',child.name):files.regular_or_missing(child);continue
        if not re.fullmatch(r's-[0-9a-f]{32}',child.name):raise MigrationError('unknown settings state retained')
        with files.anchor(child):
            try:raw=files.read(child/'.manager.json',4096)
            except FileNotFoundError:
                for item in child.iterdir():
                    if item.name=='.manager.lock' or re.fullmatch(r'\.manager-init-[0-9a-f]{32}',item.name):
                        files.regular_or_missing(item)
                    elif item.name=='.transactions':
                        with files.anchor(item):
                            if any(item.iterdir()):raise MigrationError('unowned settings transaction retained')
                    else:raise MigrationError('unrecognized settings preparation retained')
                continue
            value=transactions._decode(raw);transactions._fields(value,('format','kind','id','target','directory'))
            instance=_File(root,child,value['target'],directory)
            instance._owner();result.append(instance)
    if len(result)>1024:raise MigrationError('settings file count limit')
    return result


@contextmanager
def _directory(root,create):
    root=files.absolute(root)
    with files.anchor(root):
        state=root/'.nf-settings'
        if not state.exists():
            if not create:yield None;return
            state.mkdir()
        with files.anchor(state),files.exclusive(state/'LOCK'):
            marker=state/'owner.json'
            try:raw=files.read(marker,4096)
            except FileNotFoundError:
                for entry in state.iterdir():
                    if entry.name=='LOCK':continue
                    if not re.fullmatch(r'\.init-[0-9a-f]{32}',entry.name):raise MigrationError('unrecognized settings directory')
                    files.regular_or_missing(entry)
                owner={'format':1,'kind':'neonforge.settings-directory','id':uuid.uuid4().hex}
                with files.staged(state/('.init-'+uuid.uuid4().hex),transactions._encode(owner),transactions._fault,'directory-owner') as staged:
                    files.move(staged,marker,replace=False)
                raw=files.read(marker,4096)
            owner=transactions._decode(raw);transactions._fields(owner,('format','kind','id'))
            if type(owner['format']) is not int or owner['format']!=1 or owner['kind']!='neonforge.settings-directory' or not isinstance(owner['id'],str) or not transactions.HEX.fullmatch(owner['id']):
                raise MigrationError('invalid settings directory owner')
            registered=_registered(root,state,owner['id']);count=0
            for instance in registered:
                with instance.locked():count+=instance.recovered
            yield root,state,owner['id'],registered,count


def _transform(old,from_version,to_version,renames,defaults):
    if not isinstance(old,dict) or type(old.get('schema_version')) is not int or old['schema_version']!=from_version:
        raise MigrationError('settings schema version mismatch')
    moved={source:dest for source,dest in renames.items() if source in old}
    result={key:value for key,value in old.items() if key not in moved}
    for source,dest in moved.items():
        if dest in result:raise MigrationError('migration destination collision')
        result[dest]=old[source]
    for key,value in defaults.items():result.setdefault(key,value)
    result['schema_version']=to_version
    return result


def migrate(file,from_version,to_version,renames,defaults):
    try:
        if type(from_version) is not int or type(to_version) is not int or not 0<=from_version<to_version<=0xffffffff:
            raise MigrationError('invalid migration version')
        if not isinstance(renames,dict) or not isinstance(defaults,dict) or 'schema_version' in renames or 'schema_version' in renames.values() or 'schema_version' in defaults:
            raise MigrationError('invalid migration map')
        for source,dest in renames.items():
            if not isinstance(source,str) or not isinstance(dest,str) or not source or not dest or '\0' in source+dest:
                raise MigrationError('invalid migration key')
        if len(_encode({'renames':renames,'defaults':defaults}))>LIMIT:raise MigrationError('migration input limit')
        file=files.absolute(file);_name(file.name);files.regular_or_missing(file)
        with _directory(file.parent,True) as (root,state,directory,registered,count):
            files.regular_or_missing(file)
            selected=None
            for instance in sorted(registered,key=lambda item:not files.ordinal_equal(item.name,file.name)):
                target=root/instance.name
                if target.exists() and os.path.samefile(target,file):
                    selected=instance;break
            if selected is None:
                if len(registered)>=1024 or len(list(state.iterdir()))>=2048:raise MigrationError('settings store count limit')
                selected=_File(root,state/('s-'+uuid.uuid4().hex),file.name,directory)
            with selected.locked():
                target=root/selected.name;before=files.read(target,LIMIT)
                result=_transform(transactions._decode(before),from_version,to_version,renames,defaults)
                after=_encode(result)
                if len(after)>LIMIT:raise MigrationError('migrated settings byte limit')
                selected.apply({target:after},[],{target:transactions._digest(before)})
                return result
    except (OSError,files.FileError,transactions.TransactionError,ValueError,TypeError,UnicodeError,RecursionError) as error:
        raise MigrationError('settings migration could not complete; originals/evidence preserved') from error


def recover(root):
    try:
        with _directory(root,False) as value:return {'recovered':0 if value is None else value[-1]}
    except (OSError,files.FileError,transactions.TransactionError,ValueError,TypeError,UnicodeError,RecursionError) as error:
        raise MigrationError('settings recovery blocked; evidence preserved') from error
