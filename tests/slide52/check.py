"""Test the firmware transition math and strip compositor in a desktop process."""
from pathlib import Path
import os
import subprocess as sp
import tempfile

here = Path(__file__).resolve().parent
board = here.parents[1] / 'board'
with tempfile.TemporaryDirectory(prefix='sf-slide52-') as folder:
    tmp = Path(folder)
    exe = tmp / ('check.exe' if os.name == 'nt' else 'check')
    sp.run([os.environ.get('ZIG', 'zig'), 'c++', '-std=c++17', '-O2', '-UNDEBUG',
            '-Wall', '-Wextra', '-I', board / 'components/snow', '-I', board / 'main',
            here / 'check.cpp', '-o', exe],
           cwd=tmp, env=dict(os.environ, ZIG_LOCAL_CACHE_DIR=str(tmp / 'cache')), check=True)
    report = sp.check_output([exe], cwd=tmp, text=True, timeout=30)
    print(report, end='')
    (here / 'results.txt').write_text(report, 'utf8')
