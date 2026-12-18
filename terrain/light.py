"""Jointly bake 51 seasonal exposures from supersampled geometry."""
from geometry import *
from relief import smooth
import sys
a=dict(np.load(here/'atlas.npz'))
light=np.load(here/'lights.npz')
anchors,slopes=light['anchors'],light['slopes']
study='--study' in sys.argv
m=dict(np.load(here/('study-material.npz' if study else 'material.npz')))
if study:slopes=np.load(here/'study-slopes.npz')
z=m['z']
u,v,w,wt,lum=[m[k] for k in 'u v w wt lum'.split()]
small,large,fine,meso=[m[k] for k in 'small large fine meso'.split()]
rib,vein,fleck,flow,fall,cracks=[m[k] for k in 'rib vein fleck flow icefall cracks'.split()]
cliff=smooth((.85-.58*wt-.42*w)/.47)
# Sharp lee-side rock teeth, white upper flutings and blue glacial ice.
load=cliff*(.302+.139*rib+.068*vein+.065*fine)+.058*small
exposed=(m['snowseed']-load+.073*vein+.045*fleck+.115*fine+.042*meso)
cover=smooth((exposed-.198)*1.66)
# Deposits collect in channels and ledges on the shaded headwall.
recess=smooth((.12-small)/.46)
rim=smooth((.66-w)/.29)
ledge=smooth((w-wt+.07)/.28)
deposit=smooth((recess*.4+ledge*.54+.16*vein+.135*rib+.08*fleck-.47)/.46)
cover=np.maximum(cover,.54*deposit*smooth((wt-.28)/.45)*smooth((z-4370)/750))

cap=smooth((z-6380)/310)
cover=np.maximum(cover,.98*cap)
cover=np.maximum(cover,flow*.94)
rock=1-cover
breakup=(.04+.085*cliff+.043*rock)*vein+(.016+.066*rock)*fleck+.042*rib
balance=(.84+.17*lum+.39*fine+.145*meso).clip(.55,1.16)
alb=(.187+.813*cover)*balance*(1+breakup+.108*rock*rib+.13*rock*small)
alb*=1+fall*(.07*m['transverse']-.42*cracks+.048*m['shear'])
alb=np.clip(alb,.072,1.043)
# Sky visibility at two scales and local microfacet inclination.
geo=(.53*m['sky']+.47*m['near'])
ao=np.clip(.98+1.08*(geo-.74)+.128*small+.18*large,.46,1.095)
height=smooth((z-4240)/2200)
shadow_ice=(flow*.85+fall*.25).clip(0,1)
cool=(1-height)*(.53+.37*rock)
def C(r,g,b):return np.array([r,g,b],dtype='f')
def shade(i):
    k=i%17
    _,az,el,_=anchors[i]
    A,E=np.radians(az),np.radians(el)
    direction=C(np.sin(A)*np.cos(E),np.cos(A)*np.cos(E),np.sin(E))
    normal=u*direction[0]+v*direction[1]+w*direction[2]
    incidence=np.maximum(normal,0)
    sky=ao*(.89+.097*w+.027*u)
    if k==0:
        ambient=C(42,78,125)
        sky=sky*(.42+.56*np.clip(.37*u+.76*v+.6*w,0,1))
    elif k in (1,15):ambient=C(68,101,158)
    elif k==16:ambient=C(87,120,175)
    else:
        ambient=C(98,134,196) if k>=13 or k<=3 else C(102,146,201) if k in (4,12) else C(109,149,200)
    amber=min(k,16-k)
    scattered=(.34+.52*height+.30*rock)*(.31 if k==0 else .93)
    base=(sky*alb*(.94+.06*height))[:,None]*ambient
    rgb=base+scattered[:,None]*C(13,30,52)
    rgb+=rock[:,None]*(C(1,3,5) if k==0 else C(-2,4,11))
    rgb+=shadow_ice[:,None]*(C(-5,6,12) if k else C(-2,1,3))
    if k==0:return rgb
    if k in (1,15,16):
        return rgb+(height*alb)[:,None]*C(16,6,4)
    # The macro occluder is a height-field shadow ray per texel. Each of the
    # nine true surface normals contributes its own light and sky visibility.
    horizon=slopes[str(i)] if study else slopes[i]
    sun=smooth((np.float32(np.tan(E))-horizon+.034)/.07)
    if not study:sun=np.repeat(sun,9)
    if amber<6:
        cutoff={2:6090,3:5360,4:4630,5:4000}[amber]
        sun*=smooth((z-cutoff+200)/400)
        if k>=12:sun*=.62
    warmth={2:C(276,89,5),3:C(254,130,22),4:C(215,152,78),5:C(164,138,99)}.get(amber,C(163,127,91))
    diffuse=(incidence**.79)*sun*ao**.39
    if amber>=5:diffuse*=.81+.15*height
    if amber in (2,3,4):
        rgb*=1-(sun*incidence**.35)[:,None]*C(.12,.36,.76 if amber==2 else .66 if amber==3 else .47)
    rgb+=((alb**.81)*diffuse)[:,None]*warmth
    rgb+=(rock*diffuse)[:,None]*C(6,7,11)
    if amber>=5:rgb*=C(.979,.984,.98)
    return np.minimum(204,rgb)+51*(1-np.exp(-np.maximum(rgb-204,0)/53))
def resolve(raw):
    # A compact reconstruction filter retains fine snow edges at 480px.
    square=raw.reshape(-1,9,3)
    kernel=np.array([.065,.115,.065,.115,.28,.115,.065,.115,.065],dtype='f')
    return np.einsum('ijk,j->ik',square,kernel)
def inspect(raw,i):
    # Native 480 px unframed colour check before RGB565 conversion.
    from PIL import Image
    name={3:'gold',6:'day',8:'noon'}[i]
    x,y=a['x'],a['y']
    visible=(x>=0)&(x<480)&(y<480)
    sky1,sky2=(C(24,53,108),C(232,155,99)) if i==3 else (C(3,57,119),C(79,160,223))
    t=np.minimum(1,np.linspace(0,1.6,480)[:,None])
    rgb=np.broadcast_to((sky1+(sky2-sky1)*t)[:,None,:],(480,480,3)).astype('f').copy()
    rgb[y[visible][::-1],x[visible][::-1]]=resolve(raw)[visible][::-1]
    Image.fromarray(np.rint(rgb).clip(0,255).astype('u1')).save(here/('east-'+name+'-480.png'))
def quantize(rgb):
    # Split by the largest variance in timeline colour. Ties are stable.
    features=rgb[[0,16,2,3,5,6,8,11,13,19,21,24,26,36,38,40,42,44,46,48]].mean(2).T
    features[:,[0,1,2,4,6,13]]*=1.23
    idx=np.arange(rgb.shape[1])
    parts=[idx]
    for d in range(13):
        children=[]
        for ids in parts:
            vals=features[ids]
            j=vals.var(0).argmax()
            n=len(ids)//2
            order=ids[np.argpartition(vals[:,j],n)]
            children.extend((order[:n],order[n:]))
        parts=children
    order=np.concatenate(parts)
    sizes=np.array(list(map(len,parts)))
    indices=np.empty(rgb.shape[1],dtype='<u2')
    indices[order]=np.repeat(np.arange(len(sizes)),sizes)
    means=np.add.reduceat(rgb[:,order,:].transpose(1,0,2).copy(),np.r_[0,np.cumsum(sizes)[:-1]],axis=0)/sizes[:,None,None]
    # Refine over all light samples rather than dropping small exposure
    # changes at an early split. Preserve rare, sharply lit cliff colours.
    from scipy.spatial import cKDTree
    full=rgb.transpose(1,0,2).reshape(len(indices),-1).copy()
    full-=full.mean(0)
    eig,vec=np.linalg.eigh(full.T@full)
    basis=full@vec[:,-10:]
    centre=np.add.reduceat(basis[order],np.r_[0,np.cumsum(sizes)[:-1]],axis=0)/sizes[:,None]
    for step in range(5):
        _,groups=cKDTree(centre).query(basis,workers=6)
        sizes=np.bincount(groups,minlength=len(centre))
        for j in range(centre.shape[1]):
            values=np.bincount(groups,weights=basis[:,j],minlength=len(centre))
            centre[:,j]=np.divide(values,sizes,out=centre[:,j],where=sizes>0)
    order=np.argsort(groups,kind='stable')
    sizes=sizes[sizes>0]
    groups=np.repeat(np.arange(len(sizes)),sizes)
    indices[order]=groups
    table=rgb[:,order,:].transpose(1,0,2).copy()
    means=np.add.reduceat(table,np.r_[0,np.cumsum(sizes)[:-1]],axis=0)/sizes[:,None,None]
    m=np.zeros((8192,51,3),dtype='f')
    m[:len(means)]=means
    return indices,m.transpose(1,0,2)
def pack(a):
    r,g,b=(a.clip(0,255)*np.array([31,63,31])/255+.5).astype(np.uint16).T
    return ((r<<11)|(g<<5)|b).T.copy()
def sky():
    src=(snow/'sprites.inc').read_text()
    daily=np.fromstring(src.split('daily[]={')[1].split('};')[0].strip().strip(','),sep=',',dtype=np.uint16).reshape(8,272)
    for i,c in enumerate([None,((16,36,83),(192,142,160)),((20,60,132),(255,189,142)),
              ((3,61,124),(71,152,215)),((2,55,111),(59,146,210)),
              ((16,79,154),(166,199,233)),((37,66,137),(254,151,102)),None]):
        if c is None:continue
        t=np.linspace(0,1,160)[:,None]**1.25
        daily[i,:160]=pack((1-t)*np.array(c[0])+t*np.array(c[1]))
    return daily
def array(f,type,name,data):
    f.write('static const '+type+' '+name+'[]={\n')
    a=data.ravel()
    for i in range(0,len(a),128):f.write(','.join(map(str,a[i:i+128].tolist()))+',\n')
    f.write('};\n')
if __name__=='__main__':
    if '--inspect' in sys.argv:
        for i in [3,6,8]:inspect(shade(i),i)
        sys.exit(0)
    plates=[]
    for i in range(51):
        raw=shade(i)
        if i in (3,6,8): inspect(raw,i)
        plates.append(resolve(raw))
    rgb=np.stack(plates).astype('f')
    ids,pal=quantize(rgb)
    err=np.abs(pal[:,ids,:]-rgb)
    print('palette RGB error MAE',err.mean(),'p95',np.percentile(err,95))
    with (snow/'meili.inc').open('w') as f:
        f.write('// Kawagarbo east, 6740 m. Modified Copernicus Sentinel data 2024 and DEM. See README.\nconstexpr int InkCount=8192;\n')
        array(f,'unsigned','strips',a['runs'])
        array(f,'unsigned char','coverage',a['coverage'])
        array(f,'Pixel','ink',ids)
        array(f,'Pixel','keys',pack(pal))
        array(f,'Pixel','daily',sky())
    print('Packed',ids.nbytes+a['runs'].nbytes+a['coverage'].nbytes+pack(pal).nbytes+sky().nbytes,'bytes')
