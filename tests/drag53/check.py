"""Replay touchscreen packets through firmware settings.cpp, with no devices or audio."""
import os
from pathlib import Path
import subprocess as sp
import tempfile

here = Path(__file__).resolve().parent
tests = here.parent
board = tests.parent / 'board'
main = board / 'main'
with tempfile.TemporaryDirectory(prefix='sf-drag53-') as folder:
    tmp = Path(folder)
    exe = tmp / ('check.exe' if os.name == 'nt' else 'check')
    sp.run([os.environ.get('ZIG', 'zig'), 'c++', '-std=c++17', '-O2', '-UNDEBUG',
            '-DSETTINGS_TEST', '-I', tests, '-I', board / 'components/snow', '-I', main,
            here / 'check.cpp', main / 'settings.cpp', '-o', exe],
           cwd=tmp, env=dict(os.environ, ZIG_LOCAL_CACHE_DIR=str(tmp / 'cache')), check=True)
    report = sp.check_output([exe], cwd=tmp, text=True, timeout=30)
    print(report, end='')
    (here / 'results.txt').write_text(report, encoding='utf8')
