import numpy as np
import rasterio as rio
from pathlib import Path
import warnings
warnings.filterwarnings('ignore',category=rio.errors.NotGeoreferencedWarning)
data=np.load('meili_10m.npz') if Path('meili_10m.npz').exists() else {k:np.load('S2B_47RMM_20241227_0_L2A_'+k+'.npy')*.0001 for k in ('red','green','blue','swir16')}
rgb=np.stack([data[k] for k in ('red','green','blue')])
rgb8=np.uint8(np.clip(np.maximum(rgb,0)**(1/2.25)*255+.5,0,255))
with rio.open('meili_truecolor.png','w',driver='PNG',height=1600,width=1600,count=3,dtype='uint8') as dst:dst.write(rgb8)
with rio.open('../meili_glo30.tif') as dem:print(dem.crs,dem.transform,dem.shape)
