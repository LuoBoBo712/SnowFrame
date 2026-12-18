"""Build a SHA-pinned, little-endian TF view, reusing V0.29 terrain.
Only the three morning plates plus a spare key (15) are affected.
Time-series control points are derived from snow highlights, not the sky.
Run python pack_meili.py, or --retrace with V0.29 intermediates available.
"""
from pathlib import Path
import sys,numpy as np,hashlib,struct,json
root=Path(__file__).resolve().parent
main=root/'board/main'
src=root/'board/components/snow/meili.inc'
def read(s,name,dtype):
    return np.fromstring(s.split(name+'[]={',1)[1].split('};',1)[0].strip().strip(','),sep=',',dtype=dtype)
text=src.read_text('ascii')
layers={'strips':read(text,'strips','<u4'),'coverage':read(text,'coverage','u1'),
        'ink':read(text,'ink','<u2'),'keys':read(text,'keys','<u2'),'daily':read(text,'daily','<u2')}
ink=layers['ink']
assert layers['strips'].size==layers['coverage'].size==560*37 and len(ink)==190867 and ink.max()<8192
keys=layers['keys'].reshape(3,17,8192)
base=keys.copy()
def pack(rgb):
    r,g,b=np.rint(np.clip(rgb,0,255)*np.array([31,63,31])/255).astype('<u2').T
    return ((r<<11)|(g<<5)|b).astype('<u2')
levels=np.array([0,.08,.18,.30,.41,.53,.64,.74,.84,1.02])
# The reference peaks go from red-orange to amber. The brightest snow
# retains yellow edges while deep folds keep their cooler indirect light.
curves={
 15:[[37,35,48],[60,41,44],[88,49,44],[140,58,42],[194,67,41],[237,77,43],[253,101,55],[255,148,74],[255,184,101],[255,207,139]],
 2:[[32,28,36],[56,36,36],[90,46,38],[148,56,35],[215,61,30],[254,74,25],[267,98,28],[266,160,52],[264,205,88],[264,231,129]],
 3:[[34,30,35],[58,38,36],[94,51,37],[154,65,32],[217,75,28],[253,93,20],[268,125,24],[265,185,49],[265,219,86],[265,236,145]],
 4:[[39,33,38],[64,42,37],[102,57,38],[159,81,38],[211,100,29],[247,130,22],[262,162,36],[265,197,59],[265,223,94],[265,242,153]]}
file=root/'source/dawn_weights.npz'
def retrace():
    sys.path.insert(0,str(root/'terrain'))
    import light as l
    assert np.array_equal(l.a['runs'],layers['strips'])
    # Integrate 3x3 footprint and compute interpolation weights per swatch.
    kernel=np.tile(np.array([.065,.115,.065,.115,.28,.115,.065,.115,.065],dtype='f'),len(ink))
    ids=np.repeat(ink,9)
    scale=np.maximum(np.bincount(ids,weights=kernel,minlength=8192),1.e-8)[:,None]
    result={}
    for season in range(3):
        for k in (15,2,3,4):
            i=season*17+(2 if k==15 else k)
            A,E=np.radians(l.anchors[i,1:3])
            norm=(l.u*np.sin(A)+l.v*np.cos(A))*np.cos(E)+l.w*np.sin(E)
            exposure=l.alb**.81*np.maximum(norm,0)**.79*l.ao**.39
            direct=np.repeat(l.smooth((np.float32(np.tan(E))-l.slopes[i]+.034)/.07),9)
            cutoff={15:6540,2:6090,3:5360,4:4630}[k]
            width=113 if k==15 else 200
            coverage=direct*l.smooth((l.z-cutoff+width)/(width*2))*l.smooth((norm+.035)/.206)
            # Retain the original diffuse contribution at shadowed samples.
            natural=l.shade(17*season+16 if k==15 else i)
            w=kernel*coverage
            def collect(weight):
                return np.bincount(ids,weights=weight,minlength=8192)
            baseRGB=np.stack([collect(kernel*(1-coverage)*natural[:,j]) for j in range(3)],1)/scale
            v=exposure.clip(0,levels[-1])
            j=np.searchsorted(levels,v,side='right').clip(1,len(levels)-1)
            t=(v-levels[j-1])/(levels[j]-levels[j-1])
            ix=ids.astype(int)*len(levels)+j
            bins=8192*len(levels)
            mix=np.bincount(ix,weights=w*t,minlength=bins)+np.bincount(ix-1,weights=w*(1-t),minlength=bins)
            result[f's{season}k{k}']=np.c_[baseRGB,mix.reshape(8192,-1)/scale].astype('f')
        print('reprojected season',season,flush=True)
    np.savez_compressed(file,**result)
if '--retrace' in sys.argv or not file.exists():retrace()
with np.load(file) as weights:
    for season in range(3):
        for k,rgb in curves.items():
            lut=weights[f's{season}k{k}']
            shade=lut[:,:3]+lut[:,3:]@np.asarray(rgb,dtype='f')
            out=pack(shade)
            source=16 if k==15 else k
            keys[season,k]=np.where(lut[:,3:].sum(1)>.004,out,base[season,source])
assert np.array_equal(base[:,5:15],keys[:,5:15])
assert np.array_equal(base[:,[0,1,16]],keys[:,[0,1,16]])
binary=bytearray(struct.pack('<8s6I',b'MEILI30',480,480,37,len(ink),8192,51))
meta=['#pragma once','// Generated from the exact TF installer by pack_meili.py. Offsets in bytes.']
for k,arr in layers.items():
    binary+=b'\0'*(-len(binary)%16)
    meta.append(f'inline constexpr unsigned meili_{k}={len(binary)};')
    binary+=arr.tobytes()
digest=hashlib.sha256(binary)
meta.append(f'inline constexpr unsigned meiliSize={len(binary)},meiliTexels={len(ink)},meiliSwatches=8192;')
meta.append('inline constexpr unsigned char meiliSHA[32]={'+','.join(map(str,digest.digest()))+'};')
(main/'meili_meta.h').write_text('\n'.join(meta)+'\n',encoding='ascii')
for path in (root,main):(path/'MEILI30.BIN').write_bytes(binary)
print('MEILI30.BIN',len(binary),digest.hexdigest())
