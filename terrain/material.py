"""Material and visibility at actual supersampled world-space ray hits."""
from geometry import *
from relief import smooth,ground_to_sensor
from numba import njit,prange,set_num_threads
@njit(cache=True,parallel=True)
def ambient(h,e,n,z):
    # Integrate the visible sky between nearby ridges along 12 ground rays.
    # Subtract self-slope separately to avoid adding soot to steep snow.
    out=np.zeros(len(e),np.float32)
    close=np.zeros_like(out)
    dirs=np.arange(12)*np.pi/6
    east=np.cos(dirs)/3
    north=np.sin(dirs)/3
    for i in prange(len(e)):
        total=0.
        near=0.
        x=(e[i]+6000)/3
        y=(n[i]+6000)/3
        for k in range(12):
            d=4.5
            horizon=0.
            a=east[k]
            b=north[k]
            for step in range(15):
                X=x+a*d;Y=y+b*d
                j=int(X);l=int(Y)
                if X<0 or Y<0 or j+1>=h.shape[1] or l+1>=h.shape[0]:break
                fx=X-j;fy=Y-l
                hill=((1-fx)*h[l,j]+fx*h[l,j+1])*(1-fy)+((1-fx)*h[l+1,j]+fx*h[l+1,j+1])*fy
                horizon=max(horizon,(hill-z[i]-.24)/d)
                if step==4:near+=horizon/np.sqrt(1+horizon*horizon)
                d*=1.48
            total+=horizon/np.sqrt(1+horizon*horizon)
        out[i]=1-total/12.
        close[i]=1-near/12.
    return out,close
def material(study=None):
    set_num_threads(min(8,__import__('os').cpu_count() or 1))
    a=np.load(here/'atlas.npz')
    e,n=a['positions'].reshape(-1,2).T.copy() if study is None else study
    h=np.load(here/'surface.npy')
    z=at(h,e,n)
    print('rays',len(z),flush=True)
    dy,dx=np.gradient(h,3.)
    u=-at(dx,e,n);v=-at(dy,e,n)
    w=1/np.sqrt(1+u*u+v*v)
    u*=w;v*=w
    del dy,dx
    # Correlated contours at 3 m, 18 m and 75 m. Convexities shed snow.
    mean=nd.gaussian_filter(h[::2,::2],3.0)
    small=(z-at(mean,e,n))/18.
    macro=nd.gaussian_filter(h[::5,::5],5.)
    large=(z-at(macro,e,n))/75.
    dy,dx=np.gradient(mean,6.)
    east=-at(dx,e,n);north=-at(dy,e,n)
    wt=1/np.sqrt(1+east**2+north**2)
    east*=wt;north*=wt
    # Convert optical data in ground coordinates once, across all seasons.
    sensor=np.load(here/'optical/meili_10m.npz')
    toR,toC=ground_to_sensor()
    r=toR.ev(n,e).astype('f')
    c=toC.ev(n,e).astype('f')
    assert r.min()>1 and c.min()>1 and r.max()<1598 and c.max()<1598
    g=sensor['red']*.33+sensor['green']*.54+sensor['blue']*.13
    sw=sample(sensor['swir16'],r,c)
    lum=sample(nd.spline_filter(g,output=np.float32),r,c,3).clip(.001,1.45)
    ndsi=(lum-sw)/(lum+sw+.005)
    contrast=np.log(g+.045)
    fine=np.log(lum+.045)-sample(nd.gaussian_filter(contrast,1.52),r,c)
    meso=sample(nd.gaussian_filter(contrast,1.52)-nd.gaussian_filter(contrast,5.),r,c)
    # Slope-weighted likelihood of a snow-filled chute. NDSI provides the
    # main material boundary. Avoid binary transitions at lithological edges.
    snowindex=smooth((ndsi-.18)/.58)
    snowseed=.56*snowindex+.32*smooth((lum-.1)/.61)+.12*smooth((wt-.3)/.48)
    snowseed+=.155*snowindex*smooth((.27-lum)/.23)
    # World-fixed fine grain. Use the height as a third coordinate so a
    # near-vertical cliff cannot stretch one ground pixel into a vertical bar.
    rng=np.random.default_rng(674029)
    tiles=[]
    if study is not None:
        tiles=list(np.load(here/'material.npz')['tiles'])
    def field(x,y,size):
        if study is None:
            bx,by=x.min(),y.min()
        else:
            bx,by,ny,nx=tiles.pop(0)
        b=((x-bx)/size+2).astype('f')
        a=((y-by)/size+2).astype('f')
        if study is None:
            ny,nx=int(a.max())+4,int(b.max())+4
            tiles.append([bx,by,ny,nx])
        table=rng.standard_normal((int(ny),int(nx)),dtype='f')
        return sample(table,a,b)*1.48
    bend=field(n,e,33)
    rib=field(n-.20*z+4.5*bend,.27*e+.1*z,11)
    vein=field(n+.3*e+2.7*rib,z+.21*n-4.6*bend,6)
    fleck=field(n+.46*e+.2*z,.62*z-.4*e,3.4)
    # Simplified glaciological mask. Tighten the fracture field around
    # the mapped Mingyong icefall instead of turning the basin into gravel.
    midline=np.interp(e,[0,1475,2395,2995,3274,3593,3892,4495,5200],[250,388,430,682,1023,1434,1645,1724,1840]).astype('f')
    axis=n-midline
    basin=smooth((1220-abs(axis))/800)*smooth((e-1050)/670)*smooth((5630-z)/480)
    flow=basin*smooth((ndsi-.32)/.36)*smooth((wt-.44)/.27)
    longitudinal=field(axis+.10*z+7*bend,.28*e+.19*z,19)
    transverse=field(e+.44*n-.31*z+9*bend+4*vein,.32*n-.03*z,14)
    shear=field(n-.34*e+5*rib,z+.62*e+4*bend,7)
    cracks=(1-smooth(abs(.85*transverse+.18*shear)/.39))+.46*(1-smooth(abs(longitudinal+.28*shear)/.33))
    icefall=flow*(.18+.82*smooth((.99-wt)/.25))*smooth((e-2160)/460)
    # Fractional sky occlusion keeps local hollows out of pure white.
    sky,near=ambient(h,e,n,z)
    print('sky',np.percentile(sky,[1,50,99]),flush=True)
    np.savez(here/('material.npz' if study is None else 'study-material.npz'),tiles=np.array(tiles,dtype='f'),e=e,n=n,z=z,u=u,v=v,w=w,wt=wt,east=east,north=north,
        fine=fine,meso=meso,small=small,large=large,lum=lum,ndsi=ndsi,snowseed=snowseed,
        bend=bend,rib=rib,vein=vein,fleck=fleck,flow=flow,icefall=icefall,cracks=cracks,
        sky=sky,near=near,transverse=transverse,shear=shear)
if __name__=='__main__':material()
