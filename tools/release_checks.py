"""Bounded archive integrity and publication-content checks."""
import hashlib
from collections import deque
from functools import lru_cache
import io
import os
import re
import struct
import zipfile


class ContentError(RuntimeError):
    pass


TAG_DIGESTS=frozenset(('7d3194f79e645c42e4396dda38be04766810ec6a00d00aced3ffc2a0a1f1a9ef','60965168ce762e949600281ba6d01fee136e5b6e8257b1f216f9025ed324474c','57de4cf40144bdf7d00010f2f5557a7d642c2b9705309bfade167dd313e2ca93','c857d09db23e6822e3600bc06ad8d58f92ed62bc8efd81c753f77048662cb97d','c70eca6b0f88f44d81a41311647e50fda1ac454ec04ffd442b0eb4743a993131','3ea125d0bff386e6754b3782b300016fc79a9cf8f8669c0a5c3db64467ddb681','c247e9808f5e81b86fef7da1aeb81d92b8e7adc18c46ee83b946efa3cb8df673','94a168d2da574b00ec6c787377278465271cf2b97e68af076fc3eee87eba8664','746d1113c358e1c93874b12761fba6298d99d01aec38a47f13df47b94d129b37','9760d607e65eafcf2cef66bf6b6d00e2c2707e9d4bebe4ab2752bfd16233adb6'))
EMAIL=re.compile(rb'[A-Za-z0-9_.+\-]+@[A-Za-z0-9.\-]+\.[A-Za-z]{2,}')
PRIVATE=re.compile(rb'(?i)(?<![A-Za-z0-9])[A-Z]:[\\/](?:Users[\\/]|a[\\/])|/(?:home|Users|__w)/')
SECRET=re.compile(rb'-----BEGIN (?:RSA |OPENSSH |EC |DSA )?PRIVATE KEY-----|\bgh[pousr]_[A-Za-z0-9]{30,}|\bgithub_pat_[A-Za-z0-9_]{40,}|\bsk-(?:proj-|ant-)?[A-Za-z0-9_-]{32,}|\b(?:AKIA|ASIA)[A-Z0-9]{16}\b|\bAIza[A-Za-z0-9_-]{35}\b|\bxox[baprs]-[A-Za-z0-9-]{20,}')
WIDE_TEXT=re.compile(rb'(?:[\x20-\x7e]\x00){4,}')
# Reviewed numeric conversion table in the compiler's read-only PE data.
NUMERIC_CONTEXT=bytes.fromhex('20684c661502264c6c1a6e4c70287224742e7640782e7a627c608620885884942646284e8a4c8c4e')


def digest(data):return hashlib.sha256(data).hexdigest()


@lru_cache(maxsize=65536)
def _reserved(value):return digest(value) in TAG_DIGESTS


def _numeric_table(data,name,match):
    start=match.start()-16;end=match.end()+16
    if name!='runtime/nf_compiler.exe' or match.group()!=NUMERIC_CONTEXT[16:24] or start<0 or data[start:end]!=NUMERIC_CONTEXT:return False
    try:
        if data[:2]!=b'MZ':return False
        pe=struct.unpack_from('<I',data,60)[0]
        if data[pe:pe+4]!=b'PE\0\0':return False
        machine,count=struct.unpack_from('<HH',data,pe+4)
        optional=struct.unpack_from('<H',data,pe+20)[0]
        if machine!=0x8664 or not 1<=count<=96 or optional<2 or struct.unpack_from('<H',data,pe+24)[0]!=0x20b:return False
        sections=pe+24+optional
        if sections+40*count>len(data):return False
        for index in range(count):
            offset=sections+40*index
            size,raw=struct.unpack_from('<II',data,offset+16)
            flags=struct.unpack_from('<I',data,offset+36)[0]
            if data[offset:offset+8].rstrip(b'\0')==b'.rdata' and flags==0x40000040 and raw<=start and end<=raw+size<=len(data):return True
    except (struct.error,OverflowError):pass
    return False


def inspect(data,name,source=None):
    views=[data]
    views.extend(match.group()[::2] for match in WIDE_TEXT.finditer(data))
    for index,view in enumerate(views):
        if PRIVATE.search(view) or SECRET.search(view):raise ContentError('private content detected')
        for match in EMAIL.finditer(view):
            if match.group()!=b'noreply@github.com' and not match.group().endswith(b'@users.noreply.github.com') and not (index==0 and _numeric_table(data,name,match)):
                raise ContentError('unapproved address detected')
        if source is not None and str(source).replace('\\','/').lower().encode() in view.replace(b'\\',b'/').lower():
            raise ContentError('local source path detected')
        for variable in ('USERNAME','COMPUTERNAME'):
            value=os.environ.get(variable,'').encode()
            if len(value)>=4 and re.search(rb'(?i)(?<![A-Za-z0-9_])'+re.escape(value)+rb'(?![A-Za-z0-9_])',view):
                raise ContentError('local identity detected')
        tokens=deque(maxlen=3)
        for match in re.finditer(rb'[A-Za-z][A-Za-z0-9_-]{1,60}',view.lower()):
            tokens.append(match.group());window=tuple(tokens)
            for count in range(1,len(window)+1):
                if _reserved(b' '.join(window[-count:])):raise ContentError('reserved publication label detected')


def archive(data,prefix,source=None):
    try:
        from forge import _safe
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            entries=z.infolist()
            if not entries or len(entries)>10000 or z.comment:raise ContentError('invalid release archive')
            total=0;result={};seen=set()
            for e in entries:
                _safe(e.filename)
                if not e.filename.startswith(prefix+'/') or e.is_dir() or e.extra or e.comment or e.flag_bits&1 or (e.external_attr>>16)&0o170000!=0o100000:
                    raise ContentError('unsupported archive entry')
                name=e.filename[len(prefix)+1:];total+=e.file_size
                if e.file_size>64*1048576 or total>128*1048576 or name.casefold() in seen:
                    raise ContentError('archive size or duplicate limit')
                if any(part in ('.git','.maintenance','.nf-settings') for part in name.split('/')) or name.split('/')[-1] in ('AGENTS.md','PROGRESS.md'):
                    raise ContentError('private archive entry')
                seen.add(name.casefold());payload=z.read(e);inspect(payload,name,source);result[name]=payload
            sums=result.get('SHA256SUMS.txt',b'').decode('utf-8').splitlines();recorded={}
            for line in sums:
                match=re.fullmatch(r'([a-f0-9]{64})  (.+)',line)
                if not match or match[2] in recorded:raise ContentError('invalid archive checksum index')
                recorded[match[2]]=match[1]
            if set(recorded)!=set(result)-{'SHA256SUMS.txt'}:raise ContentError('incomplete archive checksums')
            if any(digest(result[name])!=value for name,value in recorded.items()):raise ContentError('archive checksum mismatch')
            return result
    except (OSError,ValueError,RuntimeError,UnicodeError,KeyError,zipfile.BadZipFile) as error:
        if isinstance(error,ContentError):raise
        raise ContentError('release archive validation failed') from error
