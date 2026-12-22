"""Compile the firmware demuxer and AAC seek path. No physical audio output."""
from pathlib import Path
from tempfile import TemporaryDirectory
import os
import subprocess as sp
import struct

here = Path(__file__).resolve().parent
main = here.parents[1] / 'board/main'
source = (main / 'music.cpp').read_text('utf8')


def make_adts(path, size, count):
    with path.open('wb') as fp:
        fp.write(b'ID3\x04\0\0\0\0\0\x04test')
        for i in range(count):
            crc = i % 2
            fp.write(bytes([255, 241 - crc, 80, 128 | size >> 11, (size >> 3) & 255,
                            (size & 7) << 5 | 31, 252]))
            fp.write(bytes(2 * crc) + struct.pack('>H', i) + bytes(size - 9 - 2 * crc))


with TemporaryDirectory(prefix='aac50-') as work:
    tmp = Path(work)
    (tmp / 'decoder.inc').write_text(source[source.index('enum class Kind'):source.index('struct Decoder {')], 'utf8')
    make_adts(tmp / 'equal.aac', 319, 127)
    make_adts(tmp / 'max.aac', 8191, 32)
    corrupt = bytearray((tmp / 'equal.aac').read_bytes())
    corrupt[14 + 90 * 319 + 2] = 0  # Wrong sampling frequency.
    (tmp / 'bad.aac').write_bytes(corrupt)
    # Generate AAC-LC packets and wrap the same data both ways, never play it.
    ff = ['ffmpeg', '-v', 'error', '-nostdin']
    sp.run(ff + ['-f','lavfi','-i','sine=frequency=88:sample_rate=44100:duration=9',
                 '-ac','2','-c:a','aac','-b:a','96k','real.m4a'], cwd=tmp, check=True)
    sp.run(ff + ['-i','real.m4a','-c:a','copy','-f','adts','real.aac'], cwd=tmp, check=True)
    exe = tmp / ('check.exe' if os.name == 'nt' else 'check')
    sp.run([os.environ.get('ZIG', 'zig'), 'c++','-std=c++17','-O2','-UNDEBUG','-Wall','-Wextra',
            '-I',tmp,'-I',main,here/'check.cpp',main/'m4a.cpp','-o',exe], cwd=tmp,
           env=dict(os.environ,ZIG_LOCAL_CACHE_DIR=str(tmp/'cache')), check=True)
    report = sp.check_output([exe],cwd=tmp,timeout=20,text=True)
    print(report,end='')
    (here/'results.txt').write_text(report,'utf8')
