"""Offline board renderer test. No device, serial, PlatformIO, or network access.

    python tests/projection.py
    python tests/projection.py --no-clouds --video
    python tests/projection.py --second 43200 --day 20803 --output tests/noon

The default time and Unix day come from the renderer headers. The 81-pose
grid uses a fixed cloud phase for repeatable comparisons. --video makes a
12-second continuous tilt demo with the firmware's 64-second wind cycle.
All checks use RGB565 before lossy video compression.
"""
import argparse
from pathlib import Path
import json
import os
import shutil
import subprocess as sp
from tempfile import TemporaryDirectory

TESTS = Path(__file__).resolve().parent
SNOW = TESTS.parent / 'board' / 'components' / 'snow'
TOOLS = TESTS / 'projection'
NAMES = ['front' if x == y == 0 else f'x{x:+d}_y{y:+d}'
         for y in (-1, 0, 1) for x in (-1, 0, 1)]


def zig_binary():
    for path in [os.environ.get('ZIG'), shutil.which('zig')]:
        if path and Path(path).is_file():
            return str(Path(path).resolve())
    try:
        import ziglang
    except ImportError:
        raise SystemExit('Set ZIG to the local Zig executable.') from None
    return str(Path(ziglang.__file__).with_name('zig.exe' if os.name == 'nt' else 'zig'))


def compile_host():
    exe = TOOLS / ('projection.exe' if os.name == 'nt' else 'projection')
    env = dict(os.environ, ZIG_LOCAL_CACHE_DIR=str(TOOLS / 'zig-cache'))
    sp.run([zig_binary(), 'c++', '-std=c++17', '-O2', '-I', str(SNOW),
            str(TESTS / 'projection.cpp'), str(SNOW / 'frame.cpp'), '-o', str(exe)],
           cwd=TOOLS, env=env, check=True)
    return str(exe)


def export_stills(ff, tmp, work):
    # Full-resolution PNGs use RGB24. Independently decode and compare them
    # with the actual emitted PPM payloads before publishing.
    src = ['-framerate', '1', '-start_number', '0', '-i', 'pose-%02d.ppm']
    sp.run(ff + src + ['-frames:v', '9', '-pix_fmt', 'rgb24', '-start_number', '0',
                       'pose-%02d.png'], cwd=tmp, check=True)
    sp.run(ff + src + ['-vf', 'scale=240:240:flags=lanczos,tile=3x3:padding=4:margin=4:color=0x080d18',
                       '-frames:v', '1', '-update', '1', 'grid.png'], cwd=tmp, check=True)
    decoded = sp.check_output(ff + ['-start_number', '0', '-i', 'pose-%02d.png',
                                   '-frames:v', '9', '-pix_fmt', 'rgb24', '-f', 'rawvideo', '-'], cwd=tmp)
    step = 480 * 480 * 3
    if len(decoded) != step * len(NAMES):
        raise RuntimeError('PNG frame count or size mismatch')
    for i, name in enumerate(NAMES):
        original = (tmp / f'pose-{i:02d}.ppm').read_bytes()
        if original != b'P6\n480 480\n255\n' + decoded[i * step:(i + 1) * step]:
            raise RuntimeError(f'PNG pixel mismatch in {name}')
        (tmp / f'pose-{i:02d}.png').replace(work / f'{name}.png')
        (tmp / f'pose-{i:02d}.ppm').replace(work / f'{name}.ppm')
    (tmp / 'grid.png').replace(work / 'grid.png')


def export_video(ff, renderer, tmp, work, output='tilt.mp4'):
    with sp.Popen(renderer + ['--frames', '360'], cwd=tmp, stdout=sp.PIPE) as source:
        try:
            sp.run(ff + ['-f', 'rawvideo', '-pixel_format', 'rgb24', '-video_size', '480x480',
                         '-framerate', '30', '-i', '-', '-an', '-c:v', 'libx264', '-preset', 'fast',
                         '-crf', '15', '-pix_fmt', 'yuv420p', '-movflags', '+faststart', 'tilt.mp4'],
                   stdin=source.stdout, cwd=tmp, check=True)
        finally:
            source.stdout.close()
        if source.wait():
            raise RuntimeError('One of the moving poses failed')
    (tmp / 'tilt.mp4').replace(work / output)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--no-clouds', action='store_true')
    p.add_argument('--meili', action='store_true')
    p.add_argument('--video', action='store_true')
    p.add_argument('--second', type=int, help='Beijing time, seconds since midnight')
    p.add_argument('--day', type=int, help='Local calendar day as days since 1970-01-01')
    p.add_argument('--output', type=Path)
    args = p.parse_args()
    if args.second is not None and not 0 <= args.second < 86400:
        p.error('second must be in 0..86399')
    ffmpeg = shutil.which('ffmpeg')
    if not ffmpeg:
        p.error('FFmpeg is required on PATH for PNG and grid export.')
    ff = [ffmpeg, '-hide_banner', '-loglevel', 'error', '-y']
    work = (args.output or TOOLS / ('clear' if args.no_clouds else 'clouds')).resolve()
    TOOLS.mkdir(parents=True, exist_ok=True)
    work.mkdir(parents=True, exist_ok=True)
    main=TESTS.parent/'board/main'
    os.environ['MEILI_PACK']=str(main/'MEILI30.BIN')
    os.environ['CLOSE_PACK']=str(main/'GGCLOSE.BIN')
    renderer = [compile_host()]
    if args.meili:renderer.append('--meili')
    if args.no_clouds:
        renderer.append('--no-clouds')
    for key in ('day', 'second'):
        if getattr(args, key) is not None:
            renderer.extend(['--' + key, str(getattr(args, key))])
    with TemporaryDirectory(prefix='run-', dir=work) as folder:
        tmp = Path(folder)
        report = json.loads(sp.check_output(renderer, cwd=tmp))
        measured = [(row['x'], row['y']) for row in report['samples']]
        expected = [(x / 4, y / 4) for y in range(-4, 5) for x in range(-4, 5)]
        if measured != expected or report['poses'] != 81:
            raise RuntimeError('Missing poses in test grid')
        export_stills(ff, tmp, work)
        report.update(png_lossless=True, grid_order=NAMES, video_frames=360 if args.video else 0)
        if args.video:
            export_video(ff, renderer, tmp, work)
            export_video(ff, renderer+['--return'], tmp, work, 'return.mp4')
        (tmp / 'report.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
        (tmp / 'report.json').replace(work / 'report.json')
    print('81 poses passed, fixed 5 px rim, 20-column guards and duplicate renders matched.')
    print(f'9 lossless stills, grid and report written to {work}')
    if args.video:
        print(work / 'tilt.mp4')


if __name__ == '__main__':
    main()
