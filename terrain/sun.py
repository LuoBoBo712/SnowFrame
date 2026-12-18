"""Seasonal illumination and self-shadowing. Read angles from firmware ephemeris."""
from geometry import *
import subprocess as sp,os,shutil
from numba import njit,prange,set_num_threads
@njit(parallel=True,cache=True)
def shadow(h,e,n,z,u,v):
    r=np.empty(len(z),np.float32)
    for i in prange(len(z)):
        # Angular height of first blocking ridges on the light ray.
        x=(e[i]+6000)/3
        y=(n[i]+6000)/3
        d=8.
        high=-3.
        while d<11000.:
            X=x+d*u/3; Y=y+d*v/3
            a=int(X);b=int(Y)
            if X<0 or Y<0 or a+1>=h.shape[1] or b+1>=h.shape[0]:break
            p=X-a;q=Y-b
            hill=(h[b,a]*(1-p)+h[b,a+1]*p)*(1-q)+(h[b+1,a]*(1-p)+h[b+1,a+1]*p)*q
            high=max(high,(hill-z[i]-1.7)/d)
            d+=max(5.,d*.043)
        r[i]=high
    return r
def sun_table():
    binary=here/'sun_angles.exe'
    zig=os.environ.get('ZIG',shutil.which('zig'))
    tools=[zig,'c++'] if zig else ['g++']
    sp.run(tools+['-O2','-std=c++17','-I'+str(snow),str(here/'sun_angles.cpp'),'-o',str(binary)],check=True)
    return np.fromstring(sp.check_output([str(binary)]).decode(),sep=' ').reshape(51,4)
if __name__=='__main__':
    a=np.load(here/'atlas.npz')
    import sys
    angles=np.load(here/'lights.npz')['anchors'] if '--reuse' in sys.argv else sun_table()
    print(angles[:17],flush=True)
    e,n,z=[a[k] for k in ('e','n','z')]
    h=np.load(here/'surface.npy')
    set_num_threads(min(6,os.cpu_count() or 1))
    val=np.zeros((len(angles),len(z)),np.float32)
    for i,(sec,az,el,horizon) in enumerate(angles):
        if 2<=i%17<=14:
            val[i]=shadow(h,e,n,z,np.sin(np.radians(az)),np.cos(np.radians(az)))
    np.savez(here/'lights.npz',slopes=val,anchors=angles)
