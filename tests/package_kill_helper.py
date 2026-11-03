"""Pause an instrumented transaction so its parent can terminate this process."""
import sys
from pathlib import Path
import time
sys.path.insert(0,sys.argv[1])
import forge
def pause(stage):
    if stage==sys.argv[4]:
        Path(sys.argv[5]).write_text('ready')
        while True:time.sleep(.1)
forge.transactions._fault=pause
if sys.argv[6]=='recover':forge.recover(Path(sys.argv[2]))
elif sys.argv[6]=='uninstall':forge.uninstall('example.original',Path(sys.argv[2]))
elif sys.argv[6]=='profile-create':forge.profile_create(Path(sys.argv[2]),'testing')
elif sys.argv[6]=='profile-select':forge.profile_select(Path(sys.argv[2]),'testing')
else:forge.install(Path(sys.argv[3]),Path(sys.argv[2]))
