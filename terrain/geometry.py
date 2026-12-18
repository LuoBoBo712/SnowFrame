"""Local east/north frame in metres. No vertical exaggeration. Camera is level."""
from pathlib import Path
import numpy as np
from scipy import ndimage as nd
from pyproj import Transformer, Geod
here=Path(__file__).resolve().parent
root=here.parent
snow=root/'board/components/snow'
lon,lat=98.6825,28.438333333333333
Z=6740.
geod=Geod(ellps='WGS84')
local=f'+proj=aeqd +lat_0={lat} +lon_0={lon} +datum=WGS84 +units=m +no_defs'
toLL=Transformer.from_crs(local,4326,always_xy=True)
toUTM=Transformer.from_crs(local,32647,always_xy=True)
def getDEM():
    cache=here/'elevation.npy'
    if not cache.exists():
        import rasterio
        with rasterio.open(here/'meili_glo30.tif') as src:
            assert src.shape==(2269,1801)
            np.save(cache,src.read(1))
    return np.load(cache)
dem=getDEM()
peak=dem.max()
assert abs(peak-6636.888)<.02
def sample(a,r,c,order=1):
    return nd.map_coordinates(a,(r,c),order=order,mode='nearest',prefilter=False)
def geo(e,n):
    ll=toLL.transform(e,n)
    return (28.78-ll[1])*3600,(ll[0]-98.44)*3600
def horizon():
    # Local tile only. Account for earth curvature at each sample, stop at edge.
    dist=np.arange(130,39000,22,dtype=float)
    x=[]
    for a in np.arange(1440).reshape(-1,90):
        ang=np.radians(a*.25)[:,None]
        r,c=geo(dist*np.sin(ang),dist*np.cos(ang))
        h=sample(dem,r,c)
        h[(r<0)|(c<0)|(r>=2268)|(c>=1800)]=-1e6
        x.append(np.rad2deg(np.arctan(((h-Z)/dist-dist/(2*6371000)).max(1))))
    # A finite DEM cannot see a distant horizon below the sea-level
    # geometric tangent. Far ridges beyond this crop remain unknown.
    dip=-np.degrees(np.arccos(6371000/(6371000+Z)))
    hor=np.rint(np.maximum(np.concatenate(x),dip)*100).astype(int)
    print('horizon:',hor.min(),hor.max())
    with (snow/'meili_horizon.h').open('w') as f:
        f.write('#pragma once\n// Local GLO-30 skyline with geometric earth limit, clockwise from north, hundredths of a degree.\nstatic constexpr short meiliHorizon100[1440]={\n')
        for line in hor.reshape(-1,40):f.write(','.join(map(str,line))+',\n')
        f.write('};\n')
def grid(step=6):
    # Use a coarse projection lattice to avoid millions of geodesic transforms.
    x=np.arange(-6000,9600+1,120)
    y=np.arange(-6000,6000+1,120)
    e,n=np.meshgrid(x,y)
    r,c=geo(e,n)
    X=np.arange(-6000,9601,step,dtype='f')
    Y=np.arange(-6000,6001,step,dtype='f')
    from scipy.interpolate import RectBivariateSpline
    def interp(arr):return RectBivariateSpline(y,x,arr)(Y,X).astype('f')
    # Interpolate DEM with cubic splines, then blend the surveyed summit height
    # into the upper cap. Retain the original rocky ridges outside the cap.
    h=sample(nd.spline_filter(dem),interp(r),interp(c),3).astype('f')
    e,n=X[None,:],Y[:,None]
    d=np.hypot(e,n)
    h+=(Z-peak)*np.exp(-d/220.)*np.exp(-(d/610.)**2)
    return h
def at(a,e,n):
    k=(len(a)-1)/12000.
    return sample(a,(n+6000)*k,(e+6000)*k)
def rays(h,R,width,pad=40,W=480,H=112,step=5):
    f=R*W/width
    d=np.arange(max(R-8950,R*.22),R+min(5600,.70*R),step,dtype='f')
    cols=(np.arange(W+2*pad,dtype='f')-pad-(W-1)/2)/f
    n=d[:,None]*cols[None,:]
    e=(R-d[:,None])+0*n
    y=H+(Z-at(h,e,n))*(f/d[:,None])
    return d,cols,y
def inspect(h,R,width):
    from PIL import Image
    d,cols,q=rays(h,R,width,0,480,112,6)
    profile=np.minimum.accumulate(q,axis=0)
    z=np.arange(480,dtype='f')
    j=np.stack([(-p).searchsorted(-z) for p in profile.T],1)
    mask=j<len(d)
    j=j.clip(0,len(d)-1)
    e=R-d[j];n=d[j]*cols[None,:]
    sy,sx=np.gradient(h,12000/(len(h)-1))
    u,v=-at(sx,e,n),-at(sy,e,n)
    t=1/(1+u*u+v*v)**.5
    grey=(.18+.72*((u*.4-v*.75+.52)*t).clip(0,1)+.1*t)
    rgb=np.stack([grey*.96,grey,.1+grey*.94],-1)
    rgb[~mask]=[.12,.35,.58]
    return Image.fromarray((rgb.clip(0,1)*255).astype('uint8'))
if __name__=='__main__':
    from PIL import Image
    horizon()
    h=grid()
    print('range',h.min(),h.max())
    out=Image.new('RGB',(1440,960))
    for i,(R,w) in enumerate([(7000,4200),(9700,4200),(14500,4200),(7000,5500),(9700,5500),(14500,5500)]):
        out.paste(inspect(h,R,w),(480*(i%3),480*(i//3)))
    out.save(here/'survey.png')
