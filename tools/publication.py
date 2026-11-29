"""Prepare test and benchmark evidence without machine-specific details."""
import argparse
import copy
import json
import math
from pathlib import Path
import re
import xml.etree.ElementTree as ET

REPORT_FIELDS={'cases','clock','compiler_msvc','configuration','iterations','runtime_version',
               'samples','schema_version','warmup_samples','artifacts','scope','comparison',
               'lua','version','environment','recorded_at_utc'}
CASE_FIELDS={'cleanup_verified','matching_listeners','median_ns_per_operation','min_ns_per_operation',
             'name','operation','operations_per_sample','p95_ns_per_operation','samples_ns_per_operation',
             'unrelated_listeners','verified_callbacks_per_sample','peak_lua_bytes','verified_operations',
             'modules_started','setup_operations','startup_samples_ns','min_startup_ns','median_startup_ns','p95_startup_ns'}
SCOPES={'standalone C ABI microbenchmarks; no game or competitor comparison',
        'standalone Lua; no external-framework or game comparison',
        'standalone host process-cycle benchmarks; no game or competitor comparison'}

def object_fields(value,allowed):
    if not isinstance(value,dict) or set(value)-allowed:
        raise ValueError('unexpected nested publication fields')

def measurement(value):
    if type(value) not in (int,float) or (type(value) is int and value.bit_length()>64) or not math.isfinite(value) or value<0:
        raise ValueError('invalid publication measurement')

def label(value):
    if not isinstance(value,str) or not re.fullmatch(r'[a-z][a-z0-9_.-]{0,127}',value):
        raise ValueError('invalid publication label')

def hash_value(value):
    if not isinstance(value,str) or not re.fullmatch(r'[0-9a-f]{64}',value):
        raise ValueError('invalid artifact hash')

def case_summary(case,comparison=False):
    object_fields(case,{'name','baseline_median_ns','candidate_median_ns','speedup'} if comparison else CASE_FIELDS)
    for key,value in case.items():
        if key=='name':label(value)
        elif key=='operation':
            if value not in ('event_emit','task_cancel','task_run'):raise ValueError('unknown benchmark operation')
        elif key=='cleanup_verified':
            if type(value) is not bool:raise ValueError('invalid cleanup result')
        elif key in ('samples_ns_per_operation','startup_samples_ns'):
            if not isinstance(value,list) or len(value)>1000:raise ValueError('invalid sample array')
            for sample in value:measurement(sample)
        else:measurement(value)
    return copy.deepcopy(case)

def report_summary(source):
    if not isinstance(source,dict) or set(source)-REPORT_FIELDS:
        raise ValueError('unexpected publication report fields')
    result=copy.deepcopy(source)
    for key in ('environment','recorded_at_utc'):result.pop(key,None)
    for key,value in result.items():
        if key=='cases':
            if not isinstance(value,list) or len(value)>64:raise ValueError('invalid case array')
            result[key]=[case_summary(case) for case in value]
        elif key=='artifacts':
            object_fields(value,{'benchmark_file','runtime_file','benchmark_sha256','runtime_sha256','host_file','host_sha256','fixture_sha256'})
            for name,item in value.items():
                if name.endswith('_sha256'):hash_value(item)
                elif item not in ('nf_benchmark.exe','NeonForge.Core.dll','neonforge.exe'):raise ValueError('unexpected artifact filename')
        elif key=='comparison':
            object_fields(value,{'baseline_runtime_sha256','cases'})
            if 'baseline_runtime_sha256' in value:hash_value(value['baseline_runtime_sha256'])
            cases=value.get('cases',[])
            if not isinstance(cases,list) or len(cases)>64:raise ValueError('invalid comparison array')
            for case in cases:case_summary(case,comparison=True)
        elif key in ('runtime_version','version','lua'):
            if not isinstance(value,str) or not re.fullmatch(r'[0-9]+\.[0-9]+\.[0-9]+(?:-[a-z0-9.]+)?',value):raise ValueError('invalid report version')
        elif key=='scope':
            if not isinstance(value,str) or value not in SCOPES:raise ValueError('unknown publication scope')
        elif key=='clock':
            if value!='std::chrono::steady_clock':raise ValueError('unknown benchmark clock')
        elif key=='configuration':
            if value not in ('Release','Debug','RelWithDebInfo','MinSizeRel'):raise ValueError('unknown benchmark configuration')
        else:measurement(value)
    json.dumps(result,ensure_ascii=False,allow_nan=False)
    return result

def test_summary(source):
    parsed=ET.fromstring(source)
    if parsed.tag not in ('testsuite','testsuites'):
        raise ValueError('unexpected test result root')
    parents={child:parent for parent in parsed.iter() for child in parent}
    for item in parsed.iter():
        if item.tag in ('failure','error','skipped') and parents[item].tag!='testcase':
            raise ValueError('unsupported suite-level test outcome')
        if item.tag=='testcase' and sum(len(item.findall(tag)) for tag in ('failure','error','skipped'))>1:
            raise ValueError('ambiguous test outcome')
        if item.tag in ('testsuite','testsuites'):
            cases=list(item.iter('testcase'))
            actual={'tests':len(cases),'failures':sum(case.find('failure') is not None for case in cases),
                    'errors':sum(case.find('error') is not None for case in cases),
                    'skipped':sum(case.find('skipped') is not None for case in cases)}
            for name,count in actual.items():
                if name in item.attrib:
                    spelling=item.attrib[name]
                    if not re.fullmatch(r'[0-9]+',spelling) or int(spelling)!=count:
                        raise ValueError('inconsistent declared test counts')
            if item.get('disabled','0')!='0':raise ValueError('unsupported disabled test count')
    output=ET.Element('testsuite',name='NEONFORGE')
    failures=errors=skipped=0
    total_time=0.0
    for case in parsed.iter('testcase'):
        name=case.get('name','')
        if not re.fullmatch(r'[A-Za-z0-9_. -]{1,128}',name):
            raise ValueError('unexpected test case name')
        duration=float(case.get('time','0'))
        if not math.isfinite(duration) or duration<0:
            raise ValueError('invalid test duration')
        total_time+=duration
        item=ET.SubElement(output,'testcase',name=name,time=str(duration))
        for tag in ('failure','error','skipped'):
            if case.find(tag) is not None:
                ET.SubElement(item,tag,message='See build diagnostics')
                failures+=tag=='failure';errors+=tag=='error';skipped+=tag=='skipped'
    if not math.isfinite(total_time):raise ValueError('invalid total test duration')
    output.attrib.update(tests=str(len(output)),failures=str(failures),errors=str(errors),
                         skipped=str(skipped),time=str(total_time))
    return ET.tostring(output,encoding='utf-8',xml_declaration=True)

def publish_evidence(source,output,allow_partial=False):
    source,output=Path(source),Path(output)
    staged={};errors=[]
    for name in ('benchmark-results.json','script-benchmark-results.json','test-results.xml'):
        path=source/name
        if allow_partial and not path.exists():continue
        try:
            if path.is_symlink() or not path.is_file() or path.stat().st_size>1048576:
                raise ValueError('evidence must be a regular bounded file')
            with path.open('rb') as handle:data=handle.read(1048577)
            if len(data)>1048576:raise ValueError('evidence byte limit')
            if name.endswith('.xml'):staged[name]=test_summary(data)
            else:staged[name]=(json.dumps(report_summary(json.loads(data)),indent=2)+'\n').encode()
        except (OSError,ValueError,ET.ParseError):
            if not allow_partial:raise
            errors.append(name)
    if not staged:raise ValueError('no valid evidence is available')
    if output.resolve()==source.resolve():raise ValueError('output must be a separate directory')
    if output.exists():raise ValueError('publication directory already exists')
    output.mkdir(parents=True)
    for name,data in staged.items():(output/name).write_bytes(data)
    if errors:raise ValueError('Invalid evidence: '+', '.join(errors))

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input-dir',type=Path,required=True)
    parser.add_argument('--output-dir',type=Path,required=True)
    parser.add_argument('--allow-partial',action='store_true')
    args=parser.parse_args()
    try:
        publish_evidence(args.input_dir,args.output_dir,args.allow_partial)
        print('Prepared publication evidence.')
        return 0
    except (OSError,ValueError,ET.ParseError) as error:
        print('Publication evidence: '+str(error))
        return 1

if __name__=='__main__':raise SystemExit(main())
