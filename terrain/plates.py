"""Build 37 front-to-back view plates in the coordinate system of the display."""
from geometry import *
from scipy.interpolate import RectBivariateSpline
import json
# Level camera. Shift the lens vertically instead of tilting the scene.
R=14800.
width=4620.
H=112
pad=40
W=480
B=37
F=R*W/width
from relief import smooth
N=3
def project(h):
    # 3 x 3 stratified rays in each display pixel. Keep nine separate 3D
    # hits, including behind guard bands that might be revealed by tilt.
    shift=(np.arange(N,dtype='f')+.5)/N-.5
    d=np.arange(R-8950,R+5600,1.5,dtype='f')
    bins=np.rint(34-87*(R/d-1)).clip(0,36).astype(int)
    start=np.searchsorted(bins,np.arange(B+1))
    assert (np.diff(start)>0).all()
    columns=W+2*pad
    cols=(np.arange(columns,dtype='f')-pad-(W-1)/2)
    stack=[]
    for delta in shift:
        slope=(cols+delta)/F
        q=np.empty((columns,len(d)),dtype='f')
        for j in range(0,columns,80):
            n=slope[j:j+80,None]*d
            q[j:j+80]=H+(Z-at(h,np.broadcast_to(R-d,n.shape),n))*(F/d)
        stack.append(q)
    # Each layer has its own exact upper contour, also when viewed obliquely.
    upper=np.stack([[q[:,u:v].min(1) for u,v in zip(start,start[1:])] for q in stack])
    top=np.rint(upper[1]).clip(0,512).astype(int)
    # Upper pixel coverage on the visible skyline, not on interior plate joins.
    frac=np.clip((top[None]+.5-upper),0,1).mean(0)
    cover=np.rint(frac*32).clip(0,32).astype('u1')
    reach=np.full(columns,480)
    coords=[]
    runs=[]
    total=0
    for band in range(B):
        end=np.maximum(top[band],reach)
        lower=top[band]
        for i in range(columns):
            runs.append((total<<10)|lower[i])
            m=end[i]-lower[i]
            if m==0:continue
            y=np.arange(lower[i],end[i],dtype='f')
            out=np.empty((m,N,N,2),dtype='f')
            for sub,q in enumerate(stack):
                a,b=start[band:band+2]
                p=q[i,a:b]
                arg=p.argmin()
                t=(y[:,None]+shift).ravel()
                j=np.searchsorted(-np.minimum.accumulate(p),-t)
                j[j>=len(p)]=arg
                k=(j-1).clip(0)
                f=np.clip((p[k]-t)/np.maximum(.0001,p[k]-p[j]),0,1)
                depth=(d[a+k]+(d[a+j]-d[a+k])*f).reshape(m,N)
                out[:,:,sub,0]=R-depth
                out[:,:,sub,1]=depth*((cols[i]+shift[sub])/F)
            coords.append(np.c_[np.full(m,i-pad,'f'),y,np.full(m,band,'f'),out.reshape(m,-1)])
            total+=m
        edge=np.minimum(lower,reach)
        reach=np.minimum(480+band+1,np.maximum.reduce((edge,np.r_[edge[0],edge[:-1]],np.r_[edge[1:],edge[-1]]))+1)
    result=np.concatenate(coords)
    print('plate samples',len(result),'crest',top.min(),'at',top.min(0).argmin()-pad,'rays',len(result)*9,flush=True)
    assert len(result)<2**22 and top.min()>=110
    return np.array(runs,dtype='u4'),cover,result
def bake():
    h=np.load(here/'surface.npy')
    assert h.shape==(4001,5201) and h[2000,2000]==6740
    runs,coverage,result=project(h)
    x,y,b=result[:,:3].astype('i2').T
    positions=result[:,3:].reshape(-1,9,2).copy()
    e,n=positions[:,4].T
    z=at(h,e,n)
    np.savez(here/'atlas.npz',runs=runs,coverage=coverage,x=x,y=y,band=b,e=e,n=n,z=z,positions=positions)
    camera=geod.fwd(lon,lat,90,R)
    landmarks=[]
    utm=Transformer.from_crs(32647,local,always_xy=True)
    for a,b in [(690,819),(838,781),(930,777),(990,752),(1018,718),(1050,677),(1080,656)]:
        E,N=utm.transform(462005+10*a,3153995-10*b)
        h0=at(h,np.array([E]),np.array([N]))[0]
        i=239.5+N*F/(R-E)
        j=H+(Z-h0)*F/(R-E)
        landmarks.append([a,b,round(E),round(N),round(float(h0)),round(i,1),round(float(j),1)])
    print(landmarks)
    (here/'camera.json').write_text(json.dumps(dict(
        summit_lon_lat_m=[lon,lat,Z],camera_lon_lat_m=[camera[0],camera[1],Z],
        axis='local west, level, +screen x north',distance_m=R,
        width_at_peak_m=width,focal_px=F,principal_point=[239.5,H],
        projection='local WGS84 AEQD tangent plane at summit, metres, vertical scale 1',
        summit_correction='103.112 m * exp(-r/220 - (r/610)^2)',
        landmarks_S2col_row_E_N_h_screenX_screenY=landmarks),indent=2))
if __name__=='__main__':bake()
