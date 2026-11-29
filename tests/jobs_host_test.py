"""A host with an orphan worker context must refuse manual DLL unload."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
build=Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix='nf-jobs-host-',dir=build) as temp:
    root=Path(temp)
    plugin=root/'mods/orphan'
    plugin.mkdir(parents=True)
    shutil.copy2(build/'nf_jobs_orphan_plugin.dll',plugin/'plugin.dll')
    (plugin/'manifest.json').write_text(json.dumps({'id':'org.neonforge.jobs.orphan','name':'Orphan lifetime fixture','version':'0.1.0','api':1,'entry':'plugin.dll','capabilities':[{'name':'nf.jobs','version':1,'required':True}]}))
    run=subprocess.run([str(build/'neonforge.exe'),'run',str(root/'mods'),str(root/'data'),'--ticks','2'],capture_output=True,timeout=15)
    assert run.returncode==1,(run.returncode,run.stderr)
    assert b'Unsafe to unload' in run.stderr,run.stderr
    assert json.loads(run.stdout)['remaining_contexts']==1
print('host retains libraries when worker ownership is incomplete')
