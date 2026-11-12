"""Compare an identity-only adapter baseline with selected offline files. Never activates an adapter."""
import argparse
from contextlib import ExitStack
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import windows_files as files

LIMIT=512*1024*1024
FIELDS={'format','game','platform','steam_build_id','product_version','executable_sha256',
        'address_metadata_sha256','engine_adapter_ready','game_tested','status'}
UNVERIFIED=['core_abi','engine_lifecycle','engine_thread','rtti','call_signatures']
CODES={'descriptor_invalid','descriptor_too_large','duplicate_key','readiness_claim_refused',
       'baseline_unavailable','input_unavailable','input_limit','input_changed','pe_invalid'}

class PolicyError(RuntimeError):
    def __init__(self,code='descriptor_invalid'):
        self.code=code if code in CODES else 'descriptor_invalid'
        super().__init__(self.code)

def _require(value,code='descriptor_invalid'):
    if not value:raise PolicyError(code)

def _pairs(items):
    value={}
    for key,item in items:
        if key in value:raise PolicyError('duplicate_key')
        value[key]=item
    return value

def parse(raw):
    _require(type(raw) is bytes and len(raw)<=16384,'descriptor_too_large')
    try:
        text=raw.decode('utf-8')
        data=json.loads(text,object_pairs_hook=_pairs,
                        parse_constant=lambda _:(_ for _ in ()).throw(PolicyError()))
        _require(type(data) is dict and set(data)==FIELDS)
        _require(type(data['format']) is int and data['format']==1)
        _require(data['game']=='Cyberpunk 2077' and data['platform']=='windows-x64-steam')
        build=data['steam_build_id']
        _require(type(build) is str and re.fullmatch('[1-9][0-9]{0,19}',build) and int(build)<1<<64)
        version=data['product_version']
        _require(type(version) is str and len(version)<=32 and
                 re.fullmatch(r'(?:0|[1-9][0-9]{0,4})(?:\.(?:0|[1-9][0-9]{0,4})){1,3}',version))
        _require(all(int(part)<=65535 for part in version.split('.')))
        for name in ['executable_sha256','address_metadata_sha256']:
            _require(type(data[name]) is str and re.fullmatch('[0-9a-f]{64}',data[name]))
        _require(data['engine_adapter_ready'] is False and data['game_tested'] is False,'readiness_claim_refused')
        status=data['status']
        _require(type(status) is str and 0<len(status)<=256 and all(ord(ch)>=32 and ord(ch)!=127 for ch in status))
        status.encode('utf-8')
        return data
    except (ValueError,UnicodeError,RecursionError,TypeError,OverflowError) as error:
        raise PolicyError() from error

def _state(stream):
    info=os.fstat(stream.fileno())
    _require(0<info.st_size<=LIMIT,'input_limit')
    _require(info.st_nlink==1,'input_changed')
    return (info.st_dev,info.st_ino,info.st_size,info.st_mtime_ns,info.st_nlink)

def _digest(stream,expected):
    stream.seek(0);digest=hashlib.sha256();total=0
    while block:=stream.read(65536):
        total+=len(block);_require(total<=expected[2],'input_changed');digest.update(block)
    _require(total==expected[2] and _state(stream)==expected,'input_changed')
    return digest.hexdigest()

def _pe(stream,size):
    dos=stream.read(64)
    _require(len(dos)==64 and dos[:2]==b'MZ','pe_invalid')
    offset=struct.unpack_from('<i',dos,60)[0]
    _require(64<=offset<=size-26,'pe_invalid')
    stream.seek(offset);pe=stream.read(26)
    _require(len(pe)==26,'pe_invalid')
    optional=struct.unpack_from('<H',pe,20)[0]
    _require(pe[:4]==b'PE\0\0' and struct.unpack_from('<H',pe,4)[0]==0x8664 and
             112<=optional<=4096 and offset+24+optional<=size and
             struct.unpack_from('<H',pe,24)[0]==0x20b and
             struct.unpack_from('<H',pe,22)[0]&2 and
             not struct.unpack_from('<H',pe,22)[0]&0x2000,'pe_invalid')

def observe(image,metadata):
    """Pin both selected inputs while obtaining bounded hashes; do not inspect processes."""
    try:
        image,metadata=files.absolute(image),files.absolute(metadata)
        with ExitStack() as stack:
            for path in (image,metadata):stack.enter_context(files.anchor(path.parent))
            executable=stack.enter_context(files._stream(image,0x80000000,1,3,'rb'))
            opaque=stack.enter_context(files._stream(metadata,0x80000000,1,3,'rb'))
            before_image,before_metadata=_state(executable),_state(opaque)
            _pe(executable,before_image[2])
            image_hash=_digest(executable,before_image)
            metadata_hash=_digest(opaque,before_metadata)
            _require(_state(executable)==before_image and _state(opaque)==before_metadata,'input_changed')
            return {'executable_sha256':image_hash,'address_metadata_sha256':metadata_hash,
                    'executable_bytes':before_image[2],'metadata_bytes':before_metadata[2],'machine':'0x8664'}
    except (OSError,ValueError,struct.error,files.FileError) as error:
        raise PolicyError('input_unavailable') from error

def _base(status):
    return {'format':1,'scope':'offline-adapter-identity','status':status,
            'activation_authorized':False,'engine_adapter_ready':False,'game_tested':False,
            'required_core_abi':1,'unverified_requirements':list(UNVERIFIED)}

def check(baseline,image,metadata):
    try:raw=files.read(files.absolute(baseline),16384)
    except (OSError,files.FileError) as error:raise PolicyError('baseline_unavailable') from error
    descriptor=parse(raw)  # Reject self-declared readiness before observing either input.
    observed=observe(image,metadata)
    reasons=[]
    if descriptor['executable_sha256']!=observed['executable_sha256']:reasons.append('executable_hash_mismatch')
    if descriptor['address_metadata_sha256']!=observed['address_metadata_sha256']:reasons.append('metadata_hash_mismatch')
    report=_base('identity_mismatch' if reasons else 'identity_match')
    canonical=json.dumps(descriptor,sort_keys=True,separators=(',',':'),ensure_ascii=False).encode('utf-8')
    report.update(baseline_sha256=hashlib.sha256(canonical).hexdigest(),observed=observed,reasons=reasons)
    return report

def main():
    parser=argparse.ArgumentParser(prog='nf-adapter-check',description=__doc__)
    parser.add_argument('baseline',type=Path);parser.add_argument('--image',type=Path,required=True)
    parser.add_argument('--metadata',type=Path,required=True)
    args=parser.parse_args()
    try:
        report=check(args.baseline,args.image,args.metadata)
        code=0 if report['status']=='identity_match' else 2
    except PolicyError as error:
        report=_base('invalid');report['reasons']=[error.code];code=1
    print(json.dumps(report,sort_keys=True,indent=2,allow_nan=False))
    return code

if __name__=='__main__':raise SystemExit(main())
