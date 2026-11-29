"""Explicit, bounded support reports containing only approved SDK/status fields."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys
import windows_files as files

ARTIFACTS={'host':'runtime/neonforge.exe','core':'runtime/NeonForge.Core.dll',
           'bootstrap':'runtime/NeonForge.Bootstrap.dll','console':'runtime/nf_console.exe',
           'compiler':'runtime/nf_compiler.exe','data':'runtime/nf_data.exe','resources':'runtime/nf_resources.exe',
           'image_inspector':'tools/nf_image.exe','image_model':'lib/NeonForge.Image.lib'}


class ReportError(RuntimeError):
    pass


def _pairs(items):
    result={}
    for key,value in items:
        if key in result:raise ReportError('duplicate report key')
        result[key]=value
    return result


def _json(raw):
    try:
        return json.loads(raw,object_pairs_hook=_pairs,
                          parse_constant=lambda _:(_ for _ in ()).throw(ReportError('nonfinite input')))
    except (ValueError,UnicodeError,RecursionError) as error:raise ReportError('invalid report input') from error


def _version(value):
    if not isinstance(value,str) or len(value)>64 or not re.fullmatch(r'(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)(?:-dev\.(0|[1-9][0-9]*))?',value):
        raise ReportError('unsupported SDK version')
    if any(int(n)>0xffffffff for n in re.findall(r'[0-9]+',value)):raise ReportError('version limit')
    return value


def _uint(value, maximum=0xffffffffffffffff):
    if type(value) is int:integer=value
    elif isinstance(value,str) and re.fullmatch(r'0|[1-9][0-9]{0,19}',value):integer=int(value)
    else:raise ReportError('invalid counter')
    if not 0<=integer<=maximum:raise ReportError('counter limit')
    return str(integer)


def _index(raw):
    try:lines=raw.decode('utf-8').splitlines()
    except UnicodeError as error:raise ReportError('invalid checksum index') from error
    if not lines or len(lines)>4096:raise ReportError('checksum entry limit')
    result={};seen=set()
    for line in lines:
        match=re.fullmatch(r'([a-f0-9]{64})  (.+)',line)
        if not match:raise ReportError('invalid checksum entry')
        digest,name=match.groups()
        if len(name)>240 or '\\' in name or ':' in name or any(part in ('','.','..') for part in name.split('/')) or any(ord(c)<32 for c in name):
            raise ReportError('invalid checksum name')
        if name.casefold() in seen:raise ReportError('duplicate checksum name')
        seen.add(name.casefold());result[name]=digest
    return result


def _runtime(raw,sdk_version):
    source=_json(raw)
    if not isinstance(source,dict) or source.get('product')!='NEONFORGE Core' or source.get('mode')!='standalone; engine services unavailable':
        raise ReportError('unsupported runtime report')
    version=_version(source.get('version'))
    counts={key:_uint(source.get(key),0xffffffff if key.startswith('remaining_') else 0xffffffffffffffff)
            for key in ('started','remaining_contexts','remaining_tasks','remaining_subscriptions','callbacks','callback_errors','callback_nanoseconds')}
    if int(counts['started'])>10000:raise ReportError('started count limit')
    order=source.get('load_order');failure=source.get('failure')
    if not isinstance(order,list) or len(order)>10000 or not isinstance(failure,str):raise ReportError('invalid runtime summary')
    return {'version':version,'matches_sdk_version':version==sdk_version,'counts':counts,
            'discovered_count':str(len(order)),'failed':bool(failure),'game_tested':False}


def create_report(sdk,runtime_report=None):
    try:
        sdk=files.absolute(sdk)
        with files.anchor(sdk):
            index=_index(files.read(sdk/'SHA256SUMS.txt',1048576))
            info_raw=files.read(sdk/'SDK-INFO.json',4096)
            if hashlib.sha256(info_raw).hexdigest()!=index.get('SDK-INFO.json'):
                raise ReportError('SDK metadata checksum mismatch')
            info=_json(info_raw)
            if not isinstance(info,dict) or set(info)!={'format','product','version','abi','engine_adapter_ready','game_tested'} or type(info['format']) is not int or info['format']!=1 or info['product']!='NEONFORGE Core' or type(info['abi']) is not int or info['abi']!=1 or info['engine_adapter_ready'] is not False or info['game_tested'] is not False:
                raise ReportError('unsupported SDK metadata')
            version=_version(info['version']);entries=[]
            for artifact,name in ARTIFACTS.items():
                expected=index.get(name)
                try:
                    data=files.read(sdk/name,64*1048576)
                    actual=hashlib.sha256(data).hexdigest()
                    state='unrecorded' if expected is None else 'match' if actual==expected else 'modified'
                except FileNotFoundError:actual=None;state='missing'
                entries.append({'artifact':artifact,'state':state,'sha256':actual,'expected_sha256':expected})
        status='mismatch' if any(e['state']=='modified' for e in entries) else 'incomplete' if any(e['state']!='match' for e in entries) else 'match'
        runtime=None if runtime_report is None else _runtime(files.read(files.absolute(runtime_report),1048576),version)
        return {'format':1,'product':'NEONFORGE Core','sdk_version':version,'abi':1,
                'scope':'offline-sdk','sdk_integrity':{'scope':'known-sdk-artifacts','status':status,'files':entries},
                'runtime':runtime,'engine_adapter_ready':False,'game_tested':False}
    except (OSError,files.FileError,KeyError,TypeError,ValueError) as error:
        raise ReportError('support input unavailable or unsupported') from error


def main():
    parser=argparse.ArgumentParser(description='Create a local support summary without paths, logs or environment data.')
    parser.add_argument('sdk',type=Path);parser.add_argument('--runtime-report',type=Path)
    args=parser.parse_args()
    try:
        result=create_report(args.sdk,args.runtime_report)
        print(json.dumps(result,sort_keys=True,indent=2,allow_nan=False))
        return 0
    except (ReportError,OSError):
        print('NEONFORGE support report: input unavailable or unsupported.',file=sys.stderr)
        return 1


if __name__=='__main__':raise SystemExit(main())
