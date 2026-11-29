"""Measure complete standalone host cycles with original SDK fixtures."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import statistics
import subprocess
import sys
import tempfile
import time
import support_report as support
import windows_files as files

IDS=('org.neonforge.example','org.neonforge.consumer','org.neonforge.lua.provider','org.neonforge.lua.consumer')
PHASES={'discovery','dependency_resolution','core_load','runtime_create','module_prepare','module_start','startup_ready','ticks','shutdown','run_total'}
PAYLOADS=('runtime/neonforge.exe','runtime/NeonForge.Core.dll',
          'examples/mods/org.neonforge.example/manifest.json','examples/mods/org.neonforge.example/plugin.dll',
          'examples/mods/org.neonforge.consumer/manifest.json','examples/mods/org.neonforge.consumer/plugin.dll',
          'examples/scripts/org.neonforge.lua.provider/manifest.json','examples/scripts/org.neonforge.lua.provider/init.lua',
          'examples/scripts/org.neonforge.lua.provider/helpers.lua',
          'examples/scripts/org.neonforge.lua.consumer/manifest.json','examples/scripts/org.neonforge.lua.consumer/init.lua')


class StartupError(RuntimeError):
    pass


def _json(raw):return support._json(raw.decode('utf-8'))
def _hash(raw):return hashlib.sha256(raw).hexdigest()


def _snapshot(sdk):
    with files.anchor(sdk):
        raw=files.read(sdk/'SDK-INFO.json',16384);info=_json(raw)
        if not isinstance(info,dict) or set(info)!={'format','product','version','abi','engine_adapter_ready','game_tested'} or type(info['format']) is not int or info['format']!=1 or info['product']!='NEONFORGE Core' or type(info['abi']) is not int or info['abi']!=1 or info['engine_adapter_ready'] is not False or info['game_tested'] is not False:
            raise StartupError('unsupported standalone SDK')
        version=support._version(info['version'])
        index=files.read(sdk/'SHA256SUMS.txt',1048576);expected=support._index(index)
        data={'SDK-INFO.json':raw}
        for name in PAYLOADS:data[name]=files.read(sdk/name,64*1048576)
        if any(expected.get(name)!=_hash(payload) for name,payload in data.items()):raise StartupError('SDK input checksum mismatch')
        data['SHA256SUMS.txt']=index
        for identifier in IDS:
            kind='scripts' if '.lua.' in identifier else 'mods'
            manifest=_json(data[f'examples/{kind}/{identifier}/manifest.json'])
            if manifest.get('id')!=identifier or manifest.get('entry')!=('init.lua' if kind=='scripts' else 'plugin.dll'):
                raise StartupError('unsupported original fixture')
        return version,data


def _uint(value):
    if type(value) is int:out=value
    elif isinstance(value,str) and re.fullmatch(r'0|[1-9][0-9]{0,19}',value):out=int(value)
    else:raise StartupError('invalid host counter')
    if not 0<=out<=0xffffffffffffffff:raise StartupError('host counter limit')
    return out


def _verify(report,data,version):
    keys={'product','version','mode','started','load_order','remaining_contexts','remaining_tasks','remaining_subscriptions','callbacks','callback_nanoseconds','callback_errors','failure','profile'}
    if not isinstance(report,dict) or set(report)!=keys or report['product']!='NEONFORGE Core' or report['version']!=version or report['mode']!='standalone; engine services unavailable' or report['failure']!='':raise StartupError('host outcome/version mismatch')
    if _uint(report['started'])!=4 or not isinstance(report['load_order'],list) or len(report['load_order'])!=4 or set(report['load_order'])!=set(IDS):raise StartupError('original mod work incomplete')
    if any(_uint(report[key])!=0 for key in ('remaining_contexts','remaining_tasks','remaining_subscriptions','callback_errors')):raise StartupError('host cleanup failed')
    callbacks=_uint(report['callbacks']);_uint(report['callback_nanoseconds'])
    if not callbacks:raise StartupError('host callback work missing')
    profile=report['profile']
    if not isinstance(profile,dict) or set(profile)!={'format','clock','complete','runtime_version','timings_ns'} or type(profile['format']) is not int or profile['format']!=1 or profile['clock']!='std::chrono::steady_clock' or profile['complete'] is not True or profile['runtime_version']!=version.split('-')[0]:raise StartupError('incomplete host profile')
    timings=profile['timings_ns']
    if not isinstance(timings,dict) or set(timings)!=PHASES:raise StartupError('host phases missing')
    timings={key:_uint(value) for key,value in timings.items()}
    total=timings['run_total'];ready=timings['startup_ready']
    before=sum(timings[key] for key in ('discovery','dependency_resolution','core_load','runtime_create','module_prepare','module_start'))
    if not total or not ready or any(value>total for value in timings.values()) or ready<before or total<ready+timings['ticks']+timings['shutdown']:raise StartupError('inconsistent host phase timing')
    for identifier in ('org.neonforge.consumer','org.neonforge.lua.consumer'):
        result=_json(files.read(data/'settings'/identifier/'result.json',16384))
        if result.get('answer')!=42 or type(result['answer']) is not int:raise StartupError('original mod result mismatch')
        if '.lua.' in identifier and result.get('largest')!='18446744073709551615':raise StartupError('original integer result mismatch')
    return timings,callbacks


def _execute(host,mods,data,version):
    start=time.perf_counter_ns()
    run=subprocess.run([str(host),'run',str(mods),str(data),'--ticks','3','--profile'],cwd=host.parent,capture_output=True,timeout=30)
    elapsed=time.perf_counter_ns()-start
    if run.returncode or len(run.stdout)>1048576 or len(run.stderr)>1048576:raise StartupError('standalone host cycle failed')
    timings,callbacks=_verify(_json(run.stdout),data,version)
    if elapsed<timings['run_total']:raise StartupError('process/profile timing mismatch')
    return elapsed,timings['startup_ready'],callbacks


def _statistics(values):
    ordered=sorted(values)
    return ordered[0],statistics.median(ordered),ordered[(len(ordered)*95+99)//100-1]


def measure(sdk,samples=7,warmup=1,workspace=None):
    try:
        if type(samples) is not int or not 1<=samples<=31 or type(warmup) is not int or not 0<=warmup<=3:raise StartupError('invalid sample counts')
        sdk=files.absolute(sdk);workspace=files.absolute(workspace or tempfile.gettempdir())
        version,payloads=_snapshot(sdk)
        cases=[];callbacks_expected=None
        with files.anchor(workspace):
            temp=tempfile.TemporaryDirectory(prefix='nf-startup-',dir=workspace)
            scratch=Path(temp.name)
            try:
                with files.anchor(scratch):
                    runtime=scratch/'runtime';runtime.mkdir();mods=scratch/'mods';mods.mkdir()
                    for name,payload in payloads.items():
                        if name.startswith('runtime/'):target=scratch/name
                        elif name.startswith('examples/'):
                            parts=name.split('/');target=mods/parts[2]/'/'.join(parts[3:])
                            target.parent.mkdir(parents=True,exist_ok=True)
                        else:continue
                        with files.anchor(target.parent):files.create(target,payload)
                    for scenario in ('fresh_data','reused_data'):
                        totals=[];starts=[];reused=scratch/'reused-data'
                        if scenario=='reused_data':
                            _,_,callbacks=_execute(runtime/'neonforge.exe',mods,reused,version)
                            if callbacks_expected is not None and callbacks!=callbacks_expected:raise StartupError('callback work changed')
                            callbacks_expected=callbacks
                        for index in range(samples+warmup):
                            data=scratch/('fresh-'+str(index)) if scenario=='fresh_data' else reused
                            total,start,callbacks=_execute(runtime/'neonforge.exe',mods,data,version)
                            if callbacks_expected is not None and callbacks!=callbacks_expected:raise StartupError('callback work changed')
                            callbacks_expected=callbacks
                            if index>=warmup:totals.append(total);starts.append(start)
                        minimum,median,p95=_statistics(totals);start_min,start_median,start_p95=_statistics(starts)
                        cases.append({'name':'host.'+scenario,'operations_per_sample':1,'verified_operations':samples,
                                      'modules_started':4,'verified_callbacks_per_sample':callbacks_expected,'setup_operations':int(scenario=='reused_data'),
                                      'samples_ns_per_operation':totals,'min_ns_per_operation':minimum,'median_ns_per_operation':median,'p95_ns_per_operation':p95,
                                      'startup_samples_ns':starts,'min_startup_ns':start_min,'median_startup_ns':start_median,'p95_startup_ns':start_p95,'cleanup_verified':True})
            finally:
                if not scratch.resolve().is_relative_to(workspace.resolve()):
                    temp._finalizer.detach();raise StartupError('scratch ownership changed')
                temp.cleanup()
        if _snapshot(sdk)!=(version,payloads):raise StartupError('SDK input changed during measurement')
        hashes={name:_hash(payload) for name,payload in sorted(payloads.items())}
        fixture=_hash(json.dumps(hashes,sort_keys=True,separators=(',',':')).encode())
        return {'schema_version':1,'version':version,'runtime_version':version.split('-')[0],
                'scope':'standalone host process-cycle benchmarks; no game or competitor comparison',
                'iterations':1,'samples':samples,'warmup_samples':warmup,'clock':'std::chrono::steady_clock',
                'artifacts':{'host_file':'neonforge.exe','runtime_file':'NeonForge.Core.dll',
                             'host_sha256':hashes['runtime/neonforge.exe'],'runtime_sha256':hashes['runtime/NeonForge.Core.dll'],'fixture_sha256':fixture},'cases':cases}
    except (OSError,ValueError,KeyError,TypeError,UnicodeError,RecursionError,subprocess.SubprocessError,files.FileError,support.ReportError) as error:
        raise StartupError('standalone process-cycle measurement failed') from error


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sdk',type=Path,required=True);parser.add_argument('--samples',type=int,default=7)
    parser.add_argument('--warmup',type=int,default=1);parser.add_argument('--workspace',type=Path);parser.add_argument('--output',type=Path)
    args=parser.parse_args()
    try:
        output=files.absolute(args.output) if args.output else None
        if output is not None and output.exists():raise StartupError('output already exists')
        report=measure(args.sdk,args.samples,args.warmup,args.workspace)
        data=(json.dumps(report,sort_keys=True,indent=2,allow_nan=False)+'\n').encode()
        if output is None:sys.stdout.buffer.write(data)
        else:
            with files.anchor(output.parent):files.create(output,data)
            print(json.dumps({'cases':len(report['cases']),'version':report['version']}))
        return 0
    except (StartupError,OSError,ValueError,files.FileError):
        print('NEONFORGE: standalone process-cycle benchmark failed.',file=sys.stderr);return 1


if __name__=='__main__':raise SystemExit(main())
