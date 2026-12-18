# A separate continuous, full-resolution elevation raycast for visual review.
# No sprites, physical housing, upsampling or lighting interpolation here.
from geometry import *
from plates import F,R,H
from material import material
from sun import shadow
from PIL import Image
import sys
def project_continuous(h):
    # 1440 wide, exact horizontal level. 1 m marching, sub-sample interpolation.
    side=1440
    d=np.arange(R-8950,R+5600,1.,dtype='f')
    slopes=(np.arange(side,dtype='f')-(side-1)*.5)/(F*3)
    cover=np.zeros((side,side),'f')
    depth=np.zeros_like(cover)
    for start in range(0,side,60):
        n=slopes[start:start+60,None]*d
        hits=(H*3+1)+(Z-at(h,np.broadcast_to(R-d,n.shape),n))*(3*F/d)
        for i,q in enumerate(hits):
            x=start+i
            top=q.min()
            y=np.arange(int(np.floor(top+.5)),side)
            cover[y,x]=np.clip(y-top+.5,0,1)
            j=np.searchsorted(-np.minimum.accumulate(q),-y)
            j[j>=len(d)]=q.argmin()
            k=(j-1).clip(0)
            f=np.clip((q[k]-y)/np.maximum(.0001,q[k]-q[j]),0,1)
            depth[y,x]=d[k]+(d[j]-d[k])*f
    mask=cover>0
    e=R-depth[mask];n=(depth*slopes)[mask]
    return e,n,cover
def main():
    h=np.load(here/'surface.npy')
    e,n,cover=project_continuous(h)
    print(len(e),'continuous intersections',flush=True)
    if 'tiles' not in np.load(here/'material.npz'):material()
    material((e,n))
    keys={3:'gold',6:'day',8:'noon'}
    angles=np.load(here/'lights.npz')['anchors']
    z=at(h,e,n)
    shadows={}
    for i in keys:
        az=np.radians(angles[i,1])
        shadows[str(i)]=shadow(h,e,n,z,np.sin(az),np.cos(az))
    np.savez(here/'study-slopes.npz',**shadows)
    sys.argv.append('--study')
    from light import shade,C
    rng=np.random.default_rng(6740)
    mask=cover>0
    opacity=cover[mask,None]
    for i,name in keys.items():
        sky1,sky2=(C(24,53,108),C(233,165,123)) if i==3 else (C(3,57,119),C(79,160,223))
        t=np.minimum(1,np.linspace(0,1.56,1440)[:,None])**1.2
        rgb=np.broadcast_to((sky1+(sky2-sky1)*t)[:,None,:],(1440,1440,3)).astype('f').copy()
        rgb+=rng.uniform(-.45,.45,(1440,1440,1))
        rgb[mask]=rgb[mask]*(1-opacity)+shade(i)*opacity
        dst=here/('east-'+name+'-1440.png')
        Image.fromarray(np.rint(rgb).clip(0,255).astype('u1')).save(dst)
        print(dst)
if __name__=='__main__':main()
