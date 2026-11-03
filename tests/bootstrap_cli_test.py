"""Validate the actual surrogate identity and explicit DLL loading."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
build=Path(sys.argv[1]).resolve()
binary=build/'nf_bootstrap_harness.exe'
def run(*args,cwd=build,executable=binary):
    return subprocess.run([str(executable),*args],cwd=cwd,capture_output=True,timeout=20)
identity=run('--identity')
assert identity.returncode==0,identity.stderr
expected=hashlib.sha256(binary.read_bytes()).hexdigest()
assert json.loads(identity.stdout)['image_sha256']==expected
with tempfile.TemporaryDirectory(prefix='nf-bootstrap-',dir=build) as temp:
    root=Path(temp)
    rejected=run('--expected-sha256','0'*64,cwd=root)
    assert rejected.returncode==1 and not rejected.stdout,rejected.stderr
    assert not (root/'data').exists(),'identity rejection created runtime storage'
    accepted=run('--expected-sha256',expected,cwd=root)
    assert accepted.returncode==0,accepted.stderr
    report=json.loads(accepted.stdout)
    assert report['hook_restored'] and report['runtime_released'] and not report['game_tested']
    missing=root/'missing';missing.mkdir()
    shutil.copy2(binary,missing/binary.name)
    absent=run(cwd=build,executable=missing/binary.name)
    assert absent.returncode==1 and not absent.stdout,absent.stderr
assert run('--unknown').returncode==2
print('surrogate executable identity and DLL-loading checks passed')
