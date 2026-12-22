"""Offline predawn regression. Run python -B tests/predawn.py.
The board renderer supplies every pixel. No camera motion, clouds, or overlays.
"""
import argparse
import json
import os
import subprocess as sp
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np
from projection import TESTS, SNOW, zig_binary

BOXES = {'peak': [218, 133, 254, 156], 'flank': [110, 193, 350, 260],
         'ice': [210, 290, 272, 345]}
STAGES = ['pink', 'fade', 'red', 'gold']


def clock(t):
    return f'{t//3600:02}:{t//60%60:02}:{t%60:02}'


def measure(im, box):
    x, y, r, b = box
    pixels = im[y:b, x:r].astype(np.float32).reshape(-1, 3)
    luma = pixels @ [.2126, .7152, .0722]
    mean = pixels.mean(axis=0, dtype=np.float64)
    return dict(rgb=mean.round(2).tolist(), y=round(float(luma.mean()), 2),
                rg=round(float(mean[0]-mean[1]), 2),
                contrast=round(float(np.percentile(luma, 90)-np.percentile(luma, 10)), 2))


def read_case(stream, stills):
    scene, date, mode, first, morning, n = map(int, stream.readline().split())
    name = ('close', 'wide', 'meili')[scene]
    key = f"{name}-{date}-{'demo' if mode else 'clock'}"
    samples, images = [], []
    for index in range(n):
        target, actual, ms = map(int, stream.readline().split())
        im = np.frombuffer(stream.read(480*480*3), np.uint8).reshape(480, 480, 3)
        images.append(im)
        samples.append(dict(offset=target-first, seconds=actual, time=clock(actual),
                            demo_ms=ms, **{k: measure(im, box) for k, box in BOXES.items()}))
    # Most pronounced red-vs-green in the diffuse interval. The reference
    # panels are always real clock samples, not adjusted copies.
    early = [i for i, row in enumerate(samples) if -1800 <= row['offset'] <= -300]
    pink = max(early, key=lambda i: samples[i]['peak']['rg'])
    fade = next(i for i, row in enumerate(samples) if row['offset']==-90)
    edge = next(i for i, row in enumerate(samples) if row['offset']==440)
    red = edge+1  # geometric horizon, after the first thin sunlit rim
    chosen = dict(pink=pink, fade=fade, red=red, gold=n-1)
    if scene==2 and date==20802 and not mode:
        stills.update({label: images[i] for label, i in chosen.items()})
    a,p,f,d,r = [samples[i]['peak'] for i in (0,pink,fade,edge,red)]
    checks = dict(
        peak_rose=p['rg']>max(a['rg'], f['rg'])+5,
        peak_faded=p['y']>f['y'],
        midtone_detail=min(samples[i]['flank']['contrast'] for i in chosen.values())>12,
        visible_in_cycle=all(samples[i]['demo_ms']>=0 for i in chosen.values()))
    if name=='meili':
        ice = samples[red]['ice']['rgb']
        checks.update(peak_relit=d['rg']>f['rg']+5 and d['y']>f['y'],
                      peak_red=r['rg']>f['rg']+35 and r['rgb'][0]>f['rgb'][0]+25,
                      ice_stays_cool=ice[2]>ice[0]+15)
    return key, dict(first=clock(first), morning=clock(morning), stages=chosen,
                     checks=checks, samples=samples)


def save(out, stills, cases):
    out.mkdir(parents=True, exist_ok=True)
    report = dict(clouds=False, pose=[0,0], regions_xyxy=BOXES, cases=cases)
    (out/'predawn.json').write_text(json.dumps(report, indent=2)+'\n', encoding='utf8')
    for label in STAGES + ['strip']:
        strip = label=='strip'
        pixels = (b''.join(stills[k].tobytes() for k in STAGES) if strip else stills[label].tobytes())
        vf = ['-vf','scale=360:360:flags=lanczos,tile=4x1'] if strip else []
        sp.run(['ffmpeg','-y','-v','error','-f','rawvideo','-pixel_format','rgb24',
                '-video_size','480x480','-i','-',*vf,'-frames:v','1','-update','1',
                str(out/f'predawn-{label}.png')],input=pixels,check=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path,default=TESTS)
    parser.add_argument('--report-only',action='store_true',help='Also export the old baseline.')
    args=parser.parse_args()
    cases, stills = {}, {}
    with TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        exe=Path(tmp)/('predawn.exe' if os.name=='nt' else 'predawn')
        env=dict(os.environ, ZIG_LOCAL_CACHE_DIR=str(Path(tmp)/'cache'),
                 MEILI_PACK=str(TESTS.parent/'board/main/MEILI30.BIN'),
                 CLOSE_PACK=str(TESTS.parent/'board/main/GGCLOSE.BIN'))
        sp.run([zig_binary(),'c++','-std=c++17','-O3','-I',SNOW,TESTS/'predawn.cpp',
                SNOW/'frame.cpp','-o',exe],cwd=TESTS.parent,env=env,check=True)
        with sp.Popen([exe],cwd=TESTS.parent,env=env,stdout=sp.PIPE) as proc:
            try:
                for case in range(18):
                    k, row=read_case(proc.stdout,stills)
                    cases[k]=row
            finally:
                proc.stdout.close()
        assert proc.returncode==0 and len(cases)==18
    save(args.output,stills,cases)
    result=cases['meili-20802-clock']
    for label,i in result['stages'].items():
        row=result['samples'][i]
        print(label,row['time'],row['peak'],row['ice']['rgb'])
    bad=[(k,c) for k,v in cases.items() for c,ok in v['checks'].items() if not ok]
    if bad and not args.report_only:raise AssertionError(bad)
    print('Checks not met: '+str(bad) if bad else 'PASS 3 scenes x 3 dates x live + demo.')


if __name__=='__main__':
    main()
