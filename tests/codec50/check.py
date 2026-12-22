"""Verify the firmware's PCM seeks on synthetic files only. No audio output or device access."""
import math
import os
from pathlib import Path
import shutil
from struct import pack_into
import subprocess as sp
import tempfile
import wave

here = Path(__file__).resolve().parent
main = here.parents[1] / 'board/main'
source = (main / 'music.cpp').read_text('utf8')


def part(start, stop):
    a = source.index(start)
    b = source.index(stop, a)
    line = source.count('\n', 0, a) + 1
    return f'#line {line} "music.cpp"\n' + source[a:b] + '\n'


def fixture(folder, rate, channels):
    # Non-repeating sweeps with different channels and a partial final block.
    frames = rate * 9 + 137
    samples = bytearray(frames * channels * 2)
    for i in range(frames):
        t = i / rate
        for c in range(channels):
            val = 13000 * math.sin(2 * math.pi * ((211 + 67*c)*t + (84 + 23*c)*t*t))
            if (i // (rate // 3)) % 2:
                val += 4300 * math.sin(2 * math.pi * (1414*t + 42*t*t))
            pack_into('<h', samples, 2 * (i * channels + c), round(val))
    stem = f'fixture-{rate}-{channels}'
    with wave.open(str(folder / (stem + '.wav')), 'wb') as wav:
        wav.setparams((channels, 2, rate, frames, 'NONE', ''))
        wav.writeframes(samples)
    names = [stem + '.wav']
    for name, flags in [
        (stem + '.flac', ['-c:a', 'flac']),
        (stem + '-vbr.mp3', ['-c:a', 'libmp3lame', '-q:a', '3']),
        (stem + '-cbr.mp3', ['-c:a', 'libmp3lame', '-b:a', '96k', '-write_xing', '0']),
    ]:
        sp.run([ffmpeg, '-nostdin', '-loglevel', 'error', '-i', names[0], *flags, name],
               cwd=folder, check=True, timeout=30)
        names.append(name)
    return names


ffmpeg = shutil.which('ffmpeg')
if not ffmpeg:
    raise SystemExit('FFmpeg with FLAC and libmp3lame encoders is required')
with tempfile.TemporaryDirectory(prefix='sf-codec50-') as temp:
    tmp = Path(temp)
    (tmp / 'format.inc').write_text(part('constexpr unsigned block=', 'struct Track {'), 'utf8')
    (tmp / 'reader.inc').write_text(part('struct Decoder {', 'struct Event {'), 'utf8')
    exe = tmp / ('check.exe' if os.name == 'nt' else 'check')
    sp.run([os.environ.get('ZIG', 'zig'), 'c++', '-std=c++17', '-O2', '-UNDEBUG',
            '-I', tmp, '-I', main, main / 'decoder.cpp', here / 'check.cpp', '-o', exe],
           cwd=tmp, env=dict(os.environ, ZIG_LOCAL_CACHE_DIR=str(tmp / 'cache')), check=True)
    names = fixture(tmp, 44100, 2) + fixture(tmp, 22050, 1)
    # Exercise more than 9,800 MP3 frames with a small synthetic compressed
    # file, so a reader that uses a sparse index must span many checkpoints.
    names.append('long-vbr.mp3')
    tone = 'aevalsrc=0.4*sin(2*PI*(230*t+0.61*t*t)):s=22050:d=257'
    sp.run([ffmpeg, '-nostdin', '-loglevel', 'error', '-f', 'lavfi', '-i', tone,
            '-c:a', 'libmp3lame', '-q:a', '4', names[-1]], cwd=tmp, check=True, timeout=30)
    report = sp.check_output([exe, *names], cwd=tmp, text=True, timeout=30)
    print(report, end='')
    (here / 'results.txt').write_text(report, 'utf8')
