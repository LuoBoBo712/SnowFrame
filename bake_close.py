"""Build the close-up sprites behind the separate V0.24 well from the original southwest DEM projection.
Usage: python bake_close.py (NumPy, Zig C++). No network, board or photographs required.
"""
import os, sys, subprocess as sp
from pathlib import Path
import numpy as np
root=Path(__file__).resolve().parent
dst=root/'board/components/snow'
src=root/'source'
wk=root/'offline'
wk.mkdir(exist_ok=True)
text=(src/'gongga480.inc').read_text()
def arr(name):
    return np.fromstring(text.split(name+'[]={')[1].split('};')[0].strip().strip(','),sep=',',dtype=np.int32)
h=arr('elevation').reshape(-1,638)
z=(h+8)//16
response=arr('response').reshape(h.shape)
# Undo the old 320-pixel stereo calibration to recover optical range in m.
d=133000/(arr('disparity')/384+20)
p=np.maximum.accumulate(np.rint(34-27*(4500/d-1)).clip(0,36).astype(int))
assert np.array_equal(np.unique(p),np.arange(37))
W,Pad,B=560,40,37
X=np.arange(79-Pad,79-Pad+W)
nz=z[:,X]
start=np.searchsorted(p,np.arange(B+1))
top=np.stack([nz[a:b].min(0).clip(max=512) for a,b in zip(start,start[1:])])
assert (top.min(1)>np.arange(B)).all()
# Adjacent sprites shift at most one sample on each axis. Propagate the
# worst possible reveal down the column and at both neighbouring columns.
reach=np.full(W,480)
runs=[]
idx=0
for b in range(B):
    stop=np.maximum(top[b],reach)
    for i in range(W):
        runs.append((idx,top[b,i],stop[i],start[b],start[b+1]))
        idx+=stop[i]-top[b,i]
    edge=np.minimum(top[b],reach)
    reach=np.minimum(480+b+1,np.maximum.reduce((edge,np.r_[edge[0],edge[:-1]],np.r_[edge[1:],edge[-1]]))+1)
runs=np.array(runs,dtype='<i4')
assert idx<2**22 and top.min()>=60 and (runs[:,2]>=runs[:,1]).all()
print('photo samples',idx,'top',top.min(),'crest x',top.min(0).argmin()-Pad,'largest run',(runs[:,2]-runs[:,1]).max())
print('near/far ranges',d[0],d[-1],'plate starts',np.round(d[start[:-1]]))
# Keep the original high-frequency albedo/normal code per ray. For each
# possible disocclusion, continue the hidden surface up to its guard.
code=np.empty(idx,dtype='<u2')
for n,(i,y0,y1,a,b) in enumerate(runs.tolist()):
    if y1<=y0: continue
    x=int(X[n%W])
    j=a
    for y in range(y1-1,y0-1,-1):
        while j+1<b and z[j,x]>y:j+=1
        code[i+y-y0]=response[j,x]
assert code.max()<6144
cpp=r"""
#include "solar.h"
#include <cstdio>
namespace snow {
using Pixel=unsigned short;
#include "gongga480.inc"
static Pixel blend(Pixel a,Pixel b,unsigned t){
    constexpr unsigned mask=0x07e0f81fu;
    unsigned l=(a|(unsigned(a)<<16))&mask, r=(b|(unsigned(b)<<16))&mask;
    unsigned m=((l*(32-t)+r*t)>>5)&mask;
    return Pixel(m|(m>>16));
}
#include "shade.h"
}
int main(){
 using namespace snow;
 auto f=fopen("palettes.raw","wb");
 if(!f)return 1;
 const int days[]={20809,20900,20990};
 const float incl[]={-10,-4.5f,0.f,1.5f,4.f,9.f,20.f};
 for(int day:days){
   auto ev=events(day);
   for(int key=0;key<=16;key++){
     bool pm=key>8;
     int idx=pm?16-key:key,sec=ev.noon;
     if(idx<7)sec=int(crossing(day,pm,incl[idx])+.5);
     if(idx==7)sec=(int(crossing(day,pm,20.)+.5)+ev.noon)/2;
     // Key 16 is spare: midnight is already shared by both halves of
     // the day. Reserve it for the shadow colour at first/last contact.
     if(key==16)sec=int(crossing(day,true,0)+.5);
     const auto* table=lightTable(day,sec,key==16);
     if(fwrite(table,2,SkyIndex,f)!=SkyIndex)return 2;
   }
 }
 fclose(f);
}
"""
if '--reuse' not in sys.argv:
    (wk/'desktop.cpp').write_text(cpp,encoding='utf8')
    sp.run([sys.executable,'-m','ziglang','c++','-O3','-std=c++17','-I'+str(src),'desktop.cpp','-o','desktop.exe'],cwd=wk,check=True)
    sp.run([str(wk/'desktop.exe')],cwd=wk,check=True)
pal=np.fromfile(wk/'palettes.raw',dtype='<u2').reshape(51,6144)
def array(f,dtype,name,a):
    a=a.ravel()
    f.write('static const '+dtype+' '+name+'[]={\n')
    for i in range(0,len(a),128):
        f.write(','.join(map(str,a[i:i+128].tolist()))+',\n')
    f.write('};\n')
tmp=dst/'parallax.tmp'
with tmp.open('w',encoding='ascii') as f:
    f.write('// Gongga southwest, 4500 m camera range. Source attribution in README.\n')
    f.write('constexpr int InkCount=6144, PlateWidth=560, Pad=40, Planes=37;\n')
    array(f,'unsigned','strips',(runs[:,0].astype(np.uint32)<<10)|runs[:,1].astype(np.uint32))
    array(f,'Pixel','ink',code)
    array(f,'Pixel','keys',pal)
tmp.replace(dst/'parallax.inc')
def cloud(f,name,N,dx,dy):
    a=arr(name+'Cloud').reshape(N,N)
    # Column-major spans, 5-bit fixed point coverage and a shade index.
    vals=[]
    offsets=[]
    for x in range(N):
        offsets.append(len(vals))
        if x<(N-480)//2-dx or x>=N-(N-480)//2+dx:continue
        c=a[:,x]
        mask=(c>>4)>0
        mask[:(N-480)//2+72-dy]=False
        mask[(N+480)//2+dy:]=False
        changes=np.flatnonzero(np.diff(np.r_[0,mask,0]))
        for y0,y1 in changes.reshape(-1,2):
            vals.extend((y0,y1))
            vals.extend((((c[y0:y1]>>4)*32+7)//15*64+(c[y0:y1]&15)).tolist())
    offsets.append(len(vals))
    array(f,'unsigned',name+'CloudIndex',np.array(offsets))
    array(f,'Pixel',name+'Cloud',np.array(vals))
    print(name,len(vals),'values')
# Keep the old sky completely intact in the central view. Only additional
# padding outside that view is reflected for a moving camera.
sky=arr('sky').reshape(480,480)
sky=np.pad(sky,44,mode='reflect').T.copy()
daily=arr('daily').reshape(8,272)
tmp=dst/'sprites.tmp'
with tmp.open('w',encoding='ascii') as f:
    array(f,'unsigned char','sky',sky)
    array(f,'Pixel','daily',daily)
    cloud(f,'mid',612,36,28)
    cloud(f,'near',672,24,12)
tmp.replace(dst/'sprites.inc')
print('Wrote 37 depth planes. The independent frame in well.inc is unchanged.')
