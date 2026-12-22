"""Exercise the real music commands and TF worker loop without any audio hardware."""
from pathlib import Path
import os
import subprocess as sp
import tempfile

here = Path(__file__).resolve().parent
main = here.parents[1] / 'board/main'
source = (main / 'music.cpp').read_text('utf8')


def section(begin, end=None, after=''):
    # Keep compiler diagnostics in terms of the lines in music.cpp.
    start = source.index(begin, source.index(after))
    stop = source.index(end, start) if end else len(source)
    line = source.count('\n', 0, start) + 1
    return f'#line {line} "music.cpp"\n' + source[start:stop] + '\n'


with tempfile.TemporaryDirectory(prefix='sf-background49-') as folder:
    tmp = Path(folder)
    (tmp / 'driver').mkdir()
    (tmp / 'driver/i2c_master.h').write_text('using i2c_master_bus_handle_t = void*;\n', 'ascii')
    # Only substitute the hardware, playlist / codec implementation and OS.
    # A test step runs the original worker loop body once, including continue.
    pieces = {
        'clock.inc': section('constexpr unsigned block=', '// M4A stores'),
        'state.inc': section('struct Event {', 'void enumerate('),
        'playback.inc': section('template<class Row>', 'void scan(){') + section('uint64_t seekFrame(', '#include "music_lookup.inc"'),
        'iteration.inc': section('        if(terminate.exchange(false))',
                                 '\n    }\n}\n}\nvoid requestSeekCheck(', 'void worker(void*)'),
        'public.inc': section('Status status(){', 'void init(){') + section('void post(Command cmd,'),
    }
    for name, contents in pieces.items():
        (tmp / name).write_text(contents, 'utf8')
    exe = tmp / ('check.exe' if os.name == 'nt' else 'check')
    sp.run([os.environ.get('ZIG', 'zig'), 'c++', '-std=c++17', '-O2', '-UNDEBUG',
            '-I', tmp, '-I', main, here / 'check.cpp', '-o', exe],
           cwd=tmp, env=dict(os.environ, ZIG_LOCAL_CACHE_DIR=str(tmp / 'cache')), check=True)
    report = sp.check_output([exe], cwd=tmp, text=True, timeout=20)
    print(report, end='')
    (here / 'results.txt').write_text(report, 'utf8')
