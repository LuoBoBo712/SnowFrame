"""3 m resampling and constrained microrelief for the local GLO-30.
Optical gradients and procedural relief describe appearance, not a new survey.
All relief is in terrain coordinates and is shared by both meshes and views.
"""
from geometry import *
from scipy.interpolate import RectBivariateSpline
import json
step=3.
def smooth(x):
    x=x.clip(0,1)
    return x*x*(3-2*x)
def ground_to_sensor():
    # Approximate the very slowly changing UTM transform by a bicubic lattice.
    E,N=np.meshgrid(np.linspace(-6000,9600,14),np.linspace(-6000,6000,11))
    x,y=toUTM.transform(E,N)
    def interp(k):return RectBivariateSpline(N[:,0],E[0],k)
    return interp((3153995-y)*.1),interp((x-462005)*.1)
def baked():
    h=grid(3)
    np.save(here/'base.npy',h)
    print('base',h.shape,h.max(),flush=True)
    a=np.load(here/'optical/meili_10m.npz')
    g=a['green']*.56+a['red']*.32+a['blue']*.12
    ndsi=(g-a['swir16'])/(g+a['swir16']+.004)
    # High-pass response in actual Sentinel-2 sun direction. Estimate small
    # ridges only where local illumination and snow index are reliable.
    meta=json.loads((here/'optical/meili_10m.json').read_text('utf8'))
    az=np.deg2rad(meta['sun_azimuth'])
    lg=np.log(.075+g)
    response=np.zeros_like(g)
    for radius,weight in [(.72,2.4),(1.45,4.2),(2.9,4.5)]:
        north,east=np.gradient(nd.gaussian_filter(lg,radius))
        response+=(east*np.sin(az)-north*np.cos(az))*weight*radius
    # Subtract long slopes. Avoid interpreting large dark-light albedo
    # boundaries as walls. Residual +/- 3.0 m on confident snow and ice.
    response-=nd.gaussian_filter(response,5.)
    conf=smooth((ndsi-.25)/.39)*smooth((g-.055)/.35)
    response=3*np.tanh(response*.53)*conf
    toR,toC=ground_to_sensor()
    rng=np.random.default_rng(28029)
    # Fixed terrain-space noise lattices, directed along the downhill vector.
    lattices=[rng.standard_normal((int(13500/k)+8,int(17100/k)+8),dtype='f') for k in [27,12,5.7,19,10]]
    # Slowly varying flow directions from a smoothed DEM. Chunking avoids
    # allocating a second set of 20M-element scratch images.
    h0=np.load(here/'base.npy',mmap_mode='r')
    sy,sx=np.gradient(nd.gaussian_filter(h0[::4,::4],2.25),12)
    E=np.arange(-6000,9601,3,dtype='f')
    for start in range(0,len(h),112):
        N=np.arange(start,min(start+112,len(h)),dtype='f')*step-6000
        s=slice(start,start+len(N))
        e,n=np.meshgrid(E,N)
        r,c=toR(N,E).astype('f'),toC(N,E).astype('f')
        lum=sample(g,r,c)
        index=sample(ndsi,r,c)
        optical=sample(response,r,c,3)
        gx,gy=at(sx,e,n),at(sy,e,n)
        slope=np.hypot(gx,gy)
        u=gx/(.012+slope);v=gy/(.012+slope)
        steep=smooth((slope-.14)/1.22)
        cliff=smooth((slope-.68)/.89)
        rock=1-smooth((index-.27)/.47)
        z=h0[s]
        def noise(j,scale,warp,extent):
            a=(n+6700+warp)/scale
            b=(e+6750+warp*.44)/scale
            if extent==0:return 2.11*sample(lattices[j],a,b,3)
            return sum(sample(lattices[j],a+k*v*extent,b+k*u*extent,1)
                       for k in (-2,-1,0,1,2))*.52
        large=noise(0,27,0,.91)
        medium=noise(1,12,large*4.,.86)
        fine=noise(2,5.7,medium*2.,.62)
        # Ridges are swept along local fall lines, with V-shaped snow chutes.
        ridges=(large*5.3+medium*2.65+fine*1.3)
        ridges+=2.2*(.45-abs(medium))
        ridges*=.11+.89*steep+.36*rock
        # Fracture detail restricted to lower, steep glacial ice.
        glacial=smooth((5500-z)/300)*smooth((index-.54)/.22)*smooth((slope-.08)/.50)
        field=noise(3,19,3.6*medium,0)
        fracture=noise(4,10,3.*field+medium,0)
        cut=np.maximum(0,1-abs(field+.25*fracture)*2.5)
        cut2=np.maximum(0,1-abs(fracture)*2.2)
        rift=glacial*(1.8*fracture-6.1*cut**2-3.8*cut2**2+1.18)
        # Record only short-wavelength variations. Match the surveyed summit
        # exactly and leave gentle accumulation basins relatively smooth.
        delta=(ridges+rift+optical)*smooth((Z-z)/58.)
        h[s]=z+np.clip(delta,-14,14)
    # Remove any residual bias using a low frequency reconstruction.
    low=nd.gaussian_filter((h-h0)[::4,::4],3.75)
    for start in range(0,len(h),192):
        j=slice(start,start+192)
        z=h0[j]
        x,y=np.meshgrid(np.arange(h.shape[1],dtype='f'),np.arange(start,start+len(z),dtype='f'))
        h[j]-=sample(low,y/4,x/4)*smooth((Z-z)/58.)
    assert h[2000,2000]==Z and h.max()==Z and np.isfinite(h).all()
    delta=h-h0
    print('3m surface',h.shape,'delta rms',np.sqrt((delta*delta).mean()),'abs p95',np.percentile(abs(delta),95),flush=True)
    np.save(here/'surface.npy',h)
if __name__=='__main__':baked()
