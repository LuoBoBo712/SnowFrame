"""Sample the actual Meili 30 s demo at 30 Hz on the host, with clouds off.
Usage: python -B tests/light_motion.py [--output tests]
The last measured step ends at the next cycle's first frame. All comparisons
use uncompressed RGB expanded from RGB565. This is not a hardware FPS test.
"""
import argparse
import json
import os
import subprocess as sp
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np
from projection import SNOW, TESTS, zig_binary

# x0, y0, x1, y1, exclusive of right/bottom. All mountain regions lie below
# the skyline. The ice region is the upper tongue of Mingyong Glacier.
boxes = dict(full=[0, 0, 480, 480], peak=[218, 133, 254, 156],
             flank=[110, 193, 350, 260], sky=[95, 68, 380, 108],
             ice=[210, 290, 272, 345])
regions = {k: np.s_[y:Y, x:X] for k, (x, y, X, Y) in boxes.items()}


def clock(second):
    return f'{second//3600:02}:{second//60%60:02}:{second%60:02}'


def read_frames(stream):
    first, noon, last = map(int, stream.readline().split())
    samples, stills = [], {}
    targets = {'morning': noon-10800, 'noon': noon, 'afternoon': noon+10800}
    for i in range(901):
        ms, sec = map(int, stream.readline().split())
        assert ms == i*1000//30
        image = np.frombuffer(stream.read(480*480*3), np.uint8).reshape(480, 480, 3)
        if not i:
            start, start_sec = image, sec
        else:
            delta = np.abs(np.subtract(image, prev, dtype=np.int16))
            samples.append((ms, sec, {k: (float(delta[r].mean()), int(delta[r].max()))
                                      for k, r in regions.items()}))
        if i < 900:
            for name, target in targets.items():
                if name not in stills or abs(sec-target) < abs(stills[name][1]-target):
                    stills[name] = (ms, sec, image)
            if first <= sec < noon:
                r, g, b = image[regions['peak']].mean(axis=(0, 1))
                score = r - g  # pick the peak's strongest red relative to green
                if 'red' not in stills or score > best:
                    best = score
                    stills['red'] = (ms, sec, image)
        prev = image
    assert sec == start_sec and np.array_equal(image, start), 'cycle seam mismatch'
    times = np.array([start_sec] + [s for _, s, _ in samples])
    steps = np.diff(times) % 86400
    assert steps.sum() == 86400 and steps.min() > 0, 'time reversed or stalled'
    return samples, stills, dict(first=clock(first), noon=clock(noon), last=clock(last))


def summarize(samples):
    result = {}
    for name in regions:
        means, maxima = np.array([d[name] for _, _, d in samples]).T
        peak = int(means.argmax())
        pixel = int(maxima.argmax())
        result[name] = dict(repeats=int((means == 0).sum()), mean_abs=round(float(means.mean()), 4),
                            max_mean_abs=round(float(means[peak]), 4), peak_ms=samples[peak][0],
                            peak_clock=clock(samples[peak][1]), max_channel=int(maxima[pixel]),
                            max_channel_ms=samples[pixel][0])
    return result


def analyze(samples, stills, events, out):
    report = dict(day=20802, frames=900, fps_sampled=30, cycle_ms=30000, clouds=False,
                  regions_xyxy=boxes, events=events, seam_equal=True,
                  seam_step_mae=round(samples[-1][2]['full'][0], 5), intervals={})
    for key, start, end in [('all', 0, 30000), ('rose', 420, 3920), ('dawn', 4300, 9880),
                            ('day', 9880, 19000), ('dusk', 19000, 26000)]:
        rows = [row for row in samples if start < row[0] <= end]
        report['intervals'][key] = dict(start_ms=start, end_ms=end, steps=len(rows),
                                        stats=summarize(rows))
    report['stills'] = {name: dict(ms=ms, clock=clock(sec),
        mean_rgb={k: image[r].mean(axis=(0, 1)).round(1).tolist() for k, r in regions.items()})
        for name, (ms, sec, image) in stills.items()}
    # Quantify just the bright flank independently of the cool crevasses.
    bright = stills['red'][2][regions['flank']].astype(np.float32)
    luma = bright @ [0.2126, 0.7152, 0.0722]
    lit = bright[luma >= np.percentile(luma, 75)]
    r, g, b = lit.T
    report['stills']['red']['upper_quartile_flank'] = dict(
        mean_rgb=lit.mean(axis=0, dtype=np.float64).round(1).tolist(),
        warm_pct=round(float(((r >= g) & (g > b + 12)).mean()*100), 1))
    # Remove a global brightness shift from the flank before measuring local
    # redistribution of light across ridges. Positive/negative changes may coexist.
    day = ['morning', 'noon', 'afternoon']
    report['flank_changes'] = {}
    for a, b in zip(day, day[1:]):
        lum = [stills[k][2][regions['flank']] @ [0.2126, 0.7152, 0.0722] for k in (a, b)]
        delta = lum[1]-lum[0]
        local = delta-delta.mean()
        report['flank_changes'][a+'_'+b] = dict(
            mean_delta=round(float(delta.mean()), 2), local_mae=round(float(abs(local).mean()), 2),
            lighter_16_pct=round(float((local > 16).mean()*100), 1),
            darker_16_pct=round(float((local < -16).mean()*100), 1))
    assert all(x['local_mae'] > 0 for x in report['flank_changes'].values())
    out.mkdir(parents=True, exist_ok=True)
    # No labels or resampling; the order and actual times are in the report.
    sp.run(['ffmpeg', '-v', 'error', '-y', '-f', 'rawvideo', '-pixel_format', 'rgb24',
            '-video_size', '480x480', '-i', '-', '-vf', 'tile=3x1', '-frames:v', '1',
            '-update', '1', str(out/'meili-daylight.png')],
           input=b''.join(stills[k][2].tobytes() for k in day), check=True)
    (out/'light_motion.json').write_text(json.dumps(report, indent=2)+'\n', encoding='utf8')
    print('PASS 900 samples, one day, first frame at 30 s identical.')
    print('Dawn:', report['intervals']['dawn']['stats']['full'])
    print('Red stage:', report['stills']['red'])
    print('Daylight:', report['flank_changes'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=TESTS)
    args = parser.parse_args()
    with TemporaryDirectory(dir=TESTS, ignore_cleanup_errors=True) as tmp:
        exe = Path(tmp) / ('motion.exe' if os.name == 'nt' else 'motion')
        env = dict(os.environ, MEILI_PACK=str(TESTS.parent/'MEILI30.BIN'),
                   ZIG_LOCAL_CACHE_DIR=str(Path(tmp)/'cache'))
        sp.run([zig_binary(), 'c++', '-std=c++17', '-O3', '-I', SNOW,
                TESTS/'light_motion.cpp', SNOW/'frame.cpp', '-o', exe], cwd=TESTS, env=env, check=True)
        with sp.Popen([exe], cwd=TESTS, env=env, stdout=sp.PIPE) as child:
            try:
                data = read_frames(child.stdout)
            finally:
                child.stdout.close()
        if child.returncode:
            raise RuntimeError(f'renderer exit {child.returncode}')
    analyze(*data, args.output)


if __name__ == '__main__':
    main()
