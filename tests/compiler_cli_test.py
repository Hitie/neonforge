"""Exercise the original compiler through its command-line tool."""
from pathlib import Path
import json
import os
import subprocess
import sys
import tempfile

build=Path(sys.argv[1]).resolve()
binary=build/('nf_compiler.exe' if os.name=='nt' else 'nf_compiler')
assert binary.exists(),'compiler command-line tool is not built'
example=Path(__file__).resolve().parents[1]/'examples/compiler/original-project.json'
original=example.read_bytes()
def run(*args,data=None):
    return subprocess.run([str(binary),*map(str,args)],input=data,capture_output=True,timeout=20)
first=run('compile',example)
assert first.returncode==0,first.stderr
plan=json.loads(first.stdout)
assert not first.stderr
assert [module['name'] for module in plan['modules']]==['demo.main','demo.math']
assert not plan['engine_adapter_ready']
streamed=run('compile','-',data=original)
assert streamed.returncode==0 and streamed.stdout==first.stdout,streamed.stderr
checked=run('check',example)
summary=json.loads(checked.stdout)
assert checked.returncode==0 and summary['valid'] and summary['cache_key']==plan['cache_key']
assert summary['modules']=='2' and not summary['engine_adapter_ready'] and not summary['game_tested']
document=json.loads(original)
with tempfile.TemporaryDirectory(prefix='nf-compiler-',dir=build) as temp:
    project=Path(temp)/'project.json'
    document['files'].reverse()
    project.write_text(json.dumps(document),encoding='utf-8')
    reordered=run('compile',project)
    assert reordered.returncode==0 and reordered.stdout==first.stdout,reordered.stderr
    document['files'][0]['source']+='// changed comment\n'
    project.write_text(json.dumps(document),encoding='utf-8')
    changed=run('check',project)
    assert changed.returncode==0 and json.loads(changed.stdout)['cache_key']!=plan['cache_key']
    broken=json.loads(original)
    broken['files'][0]['source']='module demo.main;\nfn bad()->i64 { return true; }\n'
    project.write_text(json.dumps(broken),encoding='utf-8')
    failed=run('compile',project)
    diagnostic=json.loads(failed.stderr)
    assert failed.returncode==1 and not failed.stdout
    assert diagnostic['code']=='type' and diagnostic['span']['file']=='src/main.nfs' and diagnostic['span']['line']=='2'
    project.write_text('{',encoding='utf-8')
    malformed=run('compile',project)
    assert malformed.returncode==1 and not malformed.stdout and json.loads(malformed.stderr)['code']=='json'
    project.write_bytes(b' '*1048577)
    oversized=run('check',project)
    assert oversized.returncode==1 and not oversized.stdout and json.loads(oversized.stderr)['code']=='limit'
    missing=run('compile',Path(temp)/'missing.json')
    assert missing.returncode==3 and not missing.stdout and json.loads(missing.stderr)['code']=='system'
assert run().returncode==2 and run('compile').returncode==2 and run('emit',example).returncode==2
assert example.read_bytes()==original
packed=run('pack','-',data=original)
assert packed.returncode==0,packed.stderr
artifact=json.loads(packed.stdout)
assert artifact['ir']==plan
verified=run('verify','-',data=packed.stdout)
assert verified.returncode==0,verified.stderr
receipt=json.loads(verified.stdout)
assert receipt['valid'] and receipt['cache_key']==plan['cache_key']
unpacked=run('unpack','-',data=packed.stdout)
assert unpacked.returncode==0 and unpacked.stdout==first.stdout,unpacked.stderr
assert run('verify','-',data=packed.stdout[:-12]).returncode==1
print('compiler CLI: passed')
