"""Pause a settings operation at a boundary for external termination."""
from pathlib import Path
import sys
import time
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import settings_migrations as migration
def pause(stage):
    if stage==sys.argv[2]:
        Path(sys.argv[3]).write_text('ready')
        while True:time.sleep(.1)
migration.transactions._fault=pause
if sys.argv[4]=='recover':migration.recover(Path(sys.argv[1]).parent)
else:migration.migrate(Path(sys.argv[1]),1,2,{'old':'new'},{'enabled':True})
