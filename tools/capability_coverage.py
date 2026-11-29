"""Check the offline foundation map against the roadmap and source references."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import sys
import package_sdk as package
import release_checks as checks
import windows_files as files

STATES=('covered','partial','research','pending')
MAP='schemas/offline-coverage.json'
ROADMAP='docs/roadmap.md'


class CoverageError(RuntimeError):
    pass


def _pairs(items):
    result={}
    for key,value in items:
        if key in result:raise CoverageError('duplicate coverage key')
        result[key]=value
    return result


def _read(root,name):
    return files.read(root/name,1048576)


def _fields(value,expected):
    if not isinstance(value,dict) or set(value)!=set(expected):raise CoverageError('invalid coverage fields')


def _text(value,maximum=1024):
    if not isinstance(value,str) or not value or len(value)>maximum or any(ord(c)<32 or ord(c)==127 for c in value):
        raise CoverageError('invalid coverage text')
    value.encode('utf-8')
    return value


def validate(source,document):
    try:
        root=files.absolute(source)
        encoded=json.dumps(document,ensure_ascii=False,allow_nan=False,sort_keys=True,separators=(',',':')).encode('utf-8')
        if len(encoded)>1048576:raise CoverageError('coverage byte limit')
        checks.inspect(encoded,MAP,root)
        _fields(document,('format','scope','engine_qualified','capabilities'))
        if type(document['format']) is not int or document['format']!=1 or document['scope']!='offline-foundations' or document['engine_qualified'] is not False:
            raise CoverageError('unsupported coverage format or engine claim')
        expected={}
        roadmap=_read(root,ROADMAP)
        for line in roadmap.decode('utf-8').splitlines():
            match=re.fullmatch(r'\| ([A-Z]+-[0-9]+) \| ([^|]+) \| ([^|]+) \|',line)
            if match:
                if match[1] in expected:raise CoverageError('duplicate roadmap ID')
                expected[match[1]]=(match[2],match[3])
        if not expected or len(expected)>1000:raise CoverageError('roadmap capability limit')
        cmake=_read(root,'CMakeLists.txt')
        known_tests=set(re.findall(rb'add_test\(NAME ([A-Za-z0-9_.-]+)\s',cmake))
        known_tests={name.decode('ascii') for name in known_tests}
        exports={path.relative_to(root).as_posix() for path in package.source_files(root)}
        rows=document['capabilities']
        if not isinstance(rows,list) or len(rows)!=len(expected):raise CoverageError('incomplete coverage map')
        seen=set()
        for row in rows:
            _fields(row,('id','title','offline','integration'))
            identifier=_text(row['id'],32)
            if identifier not in expected or identifier in seen:raise CoverageError('unknown or duplicate coverage ID')
            seen.add(identifier)
            offline,integration=row['offline'],row['integration']
            _fields(offline,('state','scope','sources','tests','docs'))
            _fields(integration,('state','acceptance'))
            if row['title']!=expected[identifier][0] or integration['acceptance']!=expected[identifier][1] or integration['state']!='unqualified':
                raise CoverageError('coverage roadmap mismatch or engine claim')
            if offline['state'] not in STATES:raise CoverageError('unknown foundation state')
            _text(offline['scope'])
            for kind in ('sources','tests','docs'):
                values=offline[kind]
                if not isinstance(values,list) or len(values)>64:raise CoverageError('coverage reference limit')
                values=[_text(value,240) for value in values]
                if len({value.casefold() for value in values})!=len(values):raise CoverageError('duplicate coverage reference')
                if offline['state']=='pending' and values:raise CoverageError('pending foundation has implementation references')
                if offline['state']!='pending' and not values:raise CoverageError('foundation lacks references')
                for value in values:
                    if kind=='tests':
                        if value not in known_tests:raise CoverageError('unknown source test name')
                    else:
                        prefixes=('docs/',) if kind=='docs' else ('src/','include/','tests/','tools/','examples/','benchmarks/')
                        if value not in exports or not value.startswith(prefixes):raise CoverageError('unsafe or missing coverage reference')
            if offline['state']=='covered' and not offline['tests']:raise CoverageError('covered foundation lacks tests')
        if seen!=set(expected):raise CoverageError('missing coverage ID')
        return {'map_sha256':hashlib.sha256(encoded).hexdigest(),'roadmap_sha256':hashlib.sha256(roadmap).hexdigest()}
    except (OSError,ValueError,TypeError,KeyError,UnicodeError,RecursionError,files.FileError,package.PackageError,checks.ContentError) as error:
        raise CoverageError('offline coverage validation failed') from error


def create_report(source):
    try:
        root=files.absolute(source)
        document=json.loads(_read(root,MAP),object_pairs_hook=_pairs,
                            parse_constant=lambda _:(_ for _ in ()).throw(CoverageError('nonfinite coverage input')))
        hashes=validate(root,document)
        counts=Counter(row['offline']['state'] for row in document['capabilities'])
        rows=[{'id':row['id'],'title':row['title'],'offline_state':row['offline']['state'],
               'offline_scope':row['offline']['scope'],'tests':row['offline']['tests'],
               'integration_state':'unqualified','integration_acceptance':row['integration']['acceptance']}
              for row in document['capabilities']]
        return {'format':1,'scope':'offline-foundations','capability_count':len(rows),
                'offline_foundations':{name:counts[name] for name in STATES},
                'engine_qualified':0,'integration_ready':False,
                'checks':{'ledger_matches':True,'exported_references_present':True,'source_test_names_known':True},
                **hashes,'capabilities':rows}
    except (OSError,ValueError,UnicodeError,RecursionError,files.FileError) as error:
        raise CoverageError('coverage input unavailable') from error


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source',type=Path,default=Path(__file__).resolve().parents[1])
    args=parser.parse_args()
    try:
        output=json.dumps(create_report(args.source),sort_keys=True,indent=2)
        if len(output)>2*1048576:raise CoverageError('coverage output limit')
        print(output);return 0
    except (CoverageError,OSError):
        print('NEONFORGE: offline coverage validation failed.',file=sys.stderr);return 1


if __name__=='__main__':raise SystemExit(main())
