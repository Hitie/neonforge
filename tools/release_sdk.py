"""Qualify and publish immutable local SDK candidates; no remote operations."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import uuid
import xml.etree.ElementTree as ET
import authoring
import package_sdk as package
import publication
import release_checks as checks
import windows_files as files

EVIDENCE=('test-results.xml','benchmark-results.json','script-benchmark-results.json')


class ReleaseError(RuntimeError):
    pass


def encode(value):return (json.dumps(value,sort_keys=True,indent=2,allow_nan=False)+'\n').encode()
def read(path,limit=64*1048576):return files.read(files.absolute(path),limit)


def check_version(source,version=None):
    try:
        version=package.VERSION if version is None else version
        expected=version.split('-')[0]
        def text(name):return (source[name] if isinstance(source,dict) else read(source/name,1048576)).decode()
        cmake=text('CMakeLists.txt')
        if re.findall(r'project\(NeonForge VERSION ([0-9.]+) LANGUAGES',cmake)!=[expected]:raise ReleaseError('source version mismatch')
        host=text('src/host.cpp')
        if set(re.findall(r'0\.[0-9]+\.[0-9]+-dev\.[0-9]+',host))!={version}:raise ReleaseError('host version mismatch')
        kernel=text('src/kernel.cpp')
        versions=re.findall(r'NF_ABI_VERSION,\s*([0-9]+),\s*([0-9]+),\s*([0-9]+),',kernel)
        if versions!=[tuple(expected.split('.'))]:raise ReleaseError('runtime version mismatch')
        patterns={'README.md':r'Current build: ([0-9.]+) development SDK','docs/status.md':r'Development SDK ([0-9.]+)\.', 'docs/api.md':r'runtime version is ([0-9.]+)\.'}
        for name,pattern in patterns.items():
            if re.findall(pattern,text(name))!=[expected]:raise ReleaseError('documentation version mismatch')
        return version
    except (OSError,ValueError,UnicodeError,files.FileError) as error:raise ReleaseError('version inputs unavailable') from error


def source_hash(source):
    entries={p.relative_to(source).as_posix():checks.digest(read(p)) for p in package.source_files(source)}
    return checks.digest(encode(entries))


def artifacts(build):
    return {name:checks.digest(read(build/name)) for name in (*package.REQUIRED_BINARIES,*package.IMPORT_LIBRARIES)}


def record_verification(source,build,evidence,expected_tests,expected_source=None):
    source_digest=source_hash(source)
    if expected_source is not None and source_digest!=expected_source:raise ReleaseError('source changed before verification receipt')
    value={'format':1,'version':package.VERSION,'source_sha256':source_digest,'artifacts':artifacts(build),
           'evidence':{name:checks.digest(read(evidence/name,1048576)) for name in EVIDENCE},'expected_tests':expected_tests}
    (evidence/'verification.json').write_bytes(encode(value))
    return value


def validated_evidence(source,build,evidence):
    value=json.loads(read(evidence/'verification.json',1048576))
    if set(value)!={'format','version','source_sha256','artifacts','evidence','expected_tests'} or type(value['format']) is not int or value['format']!=1 or value['version']!=package.VERSION or value['source_sha256']!=source_hash(source) or value['artifacts']!=artifacts(build):
        raise ReleaseError('verification does not match source/build')
    raw={name:read(evidence/name,1048576) for name in EVIDENCE}
    if value['evidence']!={name:checks.digest(data) for name,data in raw.items()}:raise ReleaseError('verification evidence changed')
    if b'<!doctype' in raw['test-results.xml'].lower() or b'<!entity' in raw['test-results.xml'].lower():raise ReleaseError('unsupported test XML')
    tests=publication.test_summary(raw['test-results.xml']);root=ET.fromstring(tests)
    names=[case.get('name') for case in root]
    expected=value['expected_tests']
    if not isinstance(expected,list) or not expected or len(expected)>4096 or len(set(names))!=len(names) or sorted(names)!=sorted(expected) or any(root.get(name)!='0' for name in ('failures','errors','skipped')):
        raise ReleaseError('incomplete or failed tests')
    native=publication.report_summary(json.loads(raw['benchmark-results.json']))
    if native.get('runtime_version')!=package.VERSION.split('-')[0] or not native.get('cases') or any(not case.get('cleanup_verified') for case in native['cases']):
        raise ReleaseError('native benchmark does not match clean runtime')
    native.setdefault('scope','standalone C ABI microbenchmarks; no game or competitor comparison')
    measured={'benchmark_file':'nf_benchmark.exe','runtime_file':'NeonForge.Core.dll','benchmark_sha256':value['artifacts']['nf_benchmark.exe'],'runtime_sha256':value['artifacts']['NeonForge.Core.dll']}
    if 'artifacts' in native and native['artifacts']!=measured:raise ReleaseError('benchmark artifact mismatch')
    native['artifacts']=measured
    lua=publication.report_summary(json.loads(raw['script-benchmark-results.json']))
    if not lua.get('cases'):raise ReleaseError('empty script benchmark')
    return {'test-results.xml':tests,'benchmark-results.json':encode(native),'script-benchmark-results.json':encode(lua)},value


def prepare(source,build,evidence,output):
    try:
        source,build,evidence,output=map(files.absolute,(source,build,evidence,output))
        if output.exists():raise ReleaseError('release destination exists')
        for name in (*package.DIRECTORIES,):
            if output.is_relative_to(source/name):raise ReleaseError('output is inside an exported source directory')
        version=check_version(source);sanitized,proof=validated_evidence(source,build,evidence)
        authoring._parent(output.parent)
        with files.anchor(output.parent):
            stage=output.parent/('.nf-release-'+uuid.uuid4().hex);stage.mkdir()
            manifest=package.build_distributions(source,build,stage)
            for name,data in sanitized.items():files.create(stage/name,data)
            result={'format':1,'version':version,'scope':'standalone-development-sdk','source_sha256':proof['source_sha256'],
                    'source':manifest['source'],'sdk':manifest['sdk'],'tests':len(proof['expected_tests']),
                    'engine_adapter_ready':False,'game_tested':False}
            files.create(stage/'release.json',encode(result))
            paths=sorted(stage.iterdir());payload={p.name:read(p) for p in paths if p.name!='SHA256SUMS.txt'}
            (stage/'SHA256SUMS.txt').write_text(''.join(checks.digest(data)+'  '+name+'\n' for name,data in sorted(payload.items())),encoding='utf-8')
            verify(stage,source)
            payload['SHA256SUMS.txt']=read(stage/'SHA256SUMS.txt')
            with files.pinned_directory(stage) as pinned:
                if {p.name for p in stage.iterdir()}!=set(payload):raise ReleaseError('staged release changed')
                for name,data in payload.items():
                    with files._stream(stage/name,0x80000000,1,3,'rb') as handle:
                        if handle.read(len(data)+1)!=data:raise ReleaseError('staged release changed')
                files.move(pinned,output,replace=False)
            return result
    except (OSError,ValueError,KeyError,TypeError,ET.ParseError,files.FileError,checks.ContentError,package.PackageError) as error:
        raise ReleaseError('release not published; inspect local qualification evidence') from error


def verify(output,source=None):
    try:
        output=files.absolute(output)
        with files.anchor(output):
            info=json.loads(read(output/'release.json',16384))
            if set(info)!={'format','version','scope','source_sha256','source','sdk','tests','engine_adapter_ready','game_tested'} or type(info['format']) is not int or info['format']!=1 or info['scope']!='standalone-development-sdk' or info['engine_adapter_ready'] is not False or info['game_tested'] is not False or type(info['tests']) is not int or info['tests']<1:
                raise ReleaseError('invalid release metadata')
            version=info['version']
            if not isinstance(info['source_sha256'],str) or not re.fullmatch(r'[a-f0-9]{64}',info['source_sha256']):raise ReleaseError('invalid source identity')
            if not isinstance(version,str) or not re.fullmatch(r'[0-9]+\.[0-9]+\.[0-9]+-dev\.[0-9]+',version):raise ReleaseError('invalid release version')
            expected={'release.json','build-manifest.json',*EVIDENCE};payloads={}
            for kind in ('source','sdk'):
                item=info[kind]
                if not isinstance(item,dict) or set(item)!={'name','bytes','sha256'}:raise ReleaseError('invalid artifact record')
                suffix='Source' if kind=='source' else 'Windows-x64-SDK'
                if item['name']!=f'NEONFORGE-Core-{version}-{suffix}.zip':raise ReleaseError('unexpected artifact name')
                data=read(output/item['name'])
                if checks.digest(data)!=item['sha256'] or len(data)!=item['bytes']:raise ReleaseError('release artifact mismatch')
                payloads[kind]=checks.archive(data,f'NEONFORGE-Core-{version}-'+('Source' if kind=='source' else 'SDK'),source)
                expected.add(item['name'])
            sums={}
            for line in read(output/'SHA256SUMS.txt',16384).decode().splitlines():
                match=re.fullmatch(r'([a-f0-9]{64})  ([A-Za-z0-9_.-]+)',line)
                if not match or match[2] in sums:raise ReleaseError('invalid release checksum index')
                sums[match[2]]=match[1]
            if set(sums)!=expected or {p.name for p in output.iterdir()}!=expected|{'SHA256SUMS.txt'}:raise ReleaseError('unexpected release files')
            for name,digest in sums.items():
                data=read(output/name)
                if checks.digest(data)!=digest:raise ReleaseError('release checksum mismatch')
                if not name.endswith('.zip'):checks.inspect(data,name,source)
            build=json.loads(read(output/'build-manifest.json',16384))
            if set(build)!={'version','status','source','sdk','source_files','sdk_files'} or build['version']!=version or build['source']!=info['source'] or build['sdk']!=info['sdk'] or build['source_files']!=len(payloads['source'])-1 or build['sdk_files']!=len(payloads['sdk'])-1:
                raise ReleaseError('build manifest mismatch')
            check_version(payloads['source'],version)
            actual_source={name:checks.digest(data) for name,data in payloads['source'].items() if name!='SHA256SUMS.txt'}
            if checks.digest(encode(actual_source))!=info['source_sha256']:raise ReleaseError('archive source identity mismatch')
            sdk_info=json.loads(payloads['sdk']['SDK-INFO.json'])
            if sdk_info!={'format':1,'product':'NEONFORGE Core','version':version,'abi':1,'engine_adapter_ready':False,'game_tested':False} or type(sdk_info['format']) is not int or type(sdk_info['abi']) is not int or sdk_info['engine_adapter_ready'] is not False or sdk_info['game_tested'] is not False:
                raise ReleaseError('SDK metadata mismatch')
            for name,data in payloads['sdk'].items():
                if name in payloads['source'] and name not in ('README.md','SHA256SUMS.txt') and payloads['source'][name]!=data:
                    raise ReleaseError('source/SDK content mismatch')
            xml=read(output/'test-results.xml',1048576)
            if b'<!doctype' in xml.lower() or b'<!entity' in xml.lower():raise ReleaseError('unsupported test XML')
            summary=ET.fromstring(publication.test_summary(xml))
            if int(summary.get('tests'))!=info['tests'] or any(summary.get(name)!='0' for name in ('failures','errors','skipped')):
                raise ReleaseError('release contains failed/incomplete tests')
            native=publication.report_summary(json.loads(read(output/'benchmark-results.json',1048576)))
            if native.get('runtime_version')!=version.split('-')[0] or not native.get('cases') or any(not case.get('cleanup_verified') for case in native['cases']):
                raise ReleaseError('release benchmark/runtime mismatch')
            images={'benchmark_file':'nf_benchmark.exe','runtime_file':'NeonForge.Core.dll','benchmark_sha256':checks.digest(payloads['sdk']['tools/nf_benchmark.exe']),'runtime_sha256':checks.digest(payloads['sdk']['runtime/NeonForge.Core.dll'])}
            if native.get('artifacts')!=images:raise ReleaseError('release benchmark artifact mismatch')
            if not publication.report_summary(json.loads(read(output/'script-benchmark-results.json',1048576))).get('cases'):
                raise ReleaseError('release script benchmark missing')
            return info
    except (OSError,ValueError,KeyError,TypeError,UnicodeError,ET.ParseError,files.FileError,checks.ContentError) as error:raise ReleaseError('release verification failed') from error


def qualify(source,build,output):
    source,build,output=map(files.absolute,(source,build,output));check_version(source)
    if output.exists():raise ReleaseError('release destination exists')
    authoring._parent(build);scratch=build/('.nf-release-evidence-'+uuid.uuid4().hex);scratch.mkdir()
    before=source_hash(source)
    commands=[['cmake','-S',str(source),'-B',str(build),'-A','x64','-DPython3_EXECUTABLE='+sys.executable],
              ['cmake','--build',str(build),'--config','Release','--parallel','2'],
              ['ctest','--test-dir',str(build),'-C','Release','--show-only=json-v1'],
              ['ctest','--test-dir',str(build),'-C','Release','--output-on-failure','--output-junit',str(scratch/'test-results.xml')],
              [sys.executable,str(source/'tools/benchmark.py'),'--executable',str(build/'Release/nf_benchmark.exe'),'--runtime',str(build/'Release/NeonForge.Core.dll'),'--iterations','256','--samples','3','--output',str(scratch/'benchmark-results.json')],
              [str(build/'Release/nf_script_benchmark.exe'),'16','3']]
    expected=None
    for index,command in enumerate(commands):
        result=subprocess.run(command,capture_output=True,timeout=900)
        (scratch/('command-'+str(index)+'.log')).write_bytes(result.stdout+result.stderr)
        if result.returncode:raise ReleaseError('qualification command failed; private evidence retained')
        if index==2:expected=[test['name'] for test in json.loads(result.stdout)['tests']]
        if index==5:(scratch/'script-benchmark-results.json').write_bytes(result.stdout)
    if source_hash(source)!=before:raise ReleaseError('source changed during qualification')
    record_verification(source,build/'Release',scratch,expected,expected_source=before)
    return prepare(source,build/'Release',scratch,output)


def main():
    parser=argparse.ArgumentParser(description=__doc__);sub=parser.add_subparsers(dest='command',required=True)
    p=sub.add_parser('qualify');p.add_argument('--source',type=Path,default=Path(__file__).resolve().parents[1]);p.add_argument('--build',type=Path,required=True);p.add_argument('--output',type=Path,required=True)
    p=sub.add_parser('verify');p.add_argument('directory',type=Path)
    args=parser.parse_args()
    try:
        result=verify(args.directory) if args.command=='verify' else qualify(args.source,args.build,args.output)
        print(json.dumps(result,sort_keys=True,indent=2));return 0
    except (ReleaseError,OSError,ValueError,files.FileError,subprocess.SubprocessError):
        print('NEONFORGE: local release qualification failed; no upload performed.',file=sys.stderr);return 1


if __name__=='__main__':raise SystemExit(main())
