"""Writes what the music test compiles, outside the repository: the patched copy of the game's sources as the port
build makes it (build/shadow.py: Jet2's edits and the port's), CRI's common blocks as an assembly file, and the
work-area macros the game sizes its ADX handles with.

    JET2=/path/to/Jet2 python3 prepare_cri.py <out>
"""
import os
import re
import subprocess
import sys
from pathlib import Path

out = Path(sys.argv[1]).resolve()
os.environ['JET2_PORT_BUILD'] = str(out / 'shadow')
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'build'))

import config  # noqa: E402
import shadow  # noqa: E402
from jet2_scripts import load_jet2_build  # noqa: E402

paths = config.Paths()
shadow.prepare(load_jet2_build(paths), paths)

# Jet2 has CRI's common blocks as one assembly file; jet2/vita/commons.py turns it into GNU .comm lines.
commons = out / 'cri_commons.S'
subprocess.run([sys.executable, '-B', str(config.VITA / 'commons.py'),
                str(paths.source / 'CRI' / 'data_00269A40.asm'), str(commons)], check=True)
commons.write_text(re.sub(r'(?m)^@.*\n', '', commons.read_text()))   # '@' starts a comment on ARM only

header = (paths.source / 'JSRF' / 'Menu' / 'CharacterPortraits.hpp').read_text(encoding='latin-1')
wanted = re.findall(r'(?m)^#define ADXT_(?:.*\\\n)*.*$', header)
(out / 'calc_work.h').write_text('typedef short Sint16;\n' + '\n'.join(wanted) + '\n')
print(paths.source)
