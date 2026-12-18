"""Acquire physical optical and scene-classification layers from open COG windows.
Usage: python get_meili.py [S2B_47RMM_20241227_0_L2A] [meili_10m] [winter.json]
"""
import rasterio as rio, numpy as np, json,sys
from pathlib import Path
from rasterio.windows import from_bounds
from rasterio.enums import Resampling
from concurrent.futures import ThreadPoolExecutor

def main():
 local_only='--local-only' in sys.argv
 if local_only:sys.argv.remove('--local-only')
 scene_id=sys.argv[1] if len(sys.argv)>1 else 'S2B_47RMM_20241227_0_L2A'
 prefix=sys.argv[2] if len(sys.argv)>2 else 'meili_10m'
 catalogue=Path(sys.argv[3] if len(sys.argv)>3 else 'winter.json')
 if not catalogue.exists() and scene_id=='S2B_47RMM_20241227_0_L2A' and len(sys.argv)<4:
  # Reuse the checked-in scene metadata and public COG links without a separate STAC export.
  record=json.loads(Path(__file__).with_name('meili_10m.json').read_text('utf8'))
  scene={'properties':{'proj:epsg':32647,'datetime':record['datetime_utc'],
         's2:product_uri':record['source_product'],'view:sun_azimuth':record['sun_azimuth'],
         'view:sun_elevation':record['sun_elevation'],'eo:cloud_cover':record['cloud_cover_scene_pct'],
         'earthsearch:boa_offset_applied':record['earthsearch:boa_offset_applied']},
         'assets':{k:{'href':url,'gsd':20 if k in ('scl','swir16') else 10,
         'raster:bands':[{'scale':0.0001}]} for k,url in record['assets'].items()}}
 else:
  scene=next(f for f in json.loads(catalogue.read_text('utf-8'))['features'] if f['id']==scene_id)
 properties=scene['properties']
 bands=['green','scl','swir16','blue','red']
 assert properties['proj:epsg']==32647
 target=(462000,3138000,478000,3154000)
 transform=rio.transform.from_origin(462000,3154000,10,10)
 meta={'source':'Contains modified Copernicus Sentinel data ('+properties['datetime'][:4]+'). Sentinel-2 Level-2A via Element 84 Earth Search / AWS Sentinel COGs.',
   'license':'https://sentinels.copernicus.eu/documents/247904/690755/Sentinel_Data_Legal_Notice',
   'catalog':'https://registry.opendata.aws/sentinel-2-l2a-cogs/',
   'attribution':'Contains modified Copernicus Sentinel data 2024',
   'item':'https://earth-search.aws.element84.com/v1/collections/sentinel-2-l2a/items/'+scene_id,
   'source_product':properties['s2:product_uri'],'datetime_utc':properties['datetime'],
   'sun_azimuth':properties['view:sun_azimuth'],'sun_elevation':properties['view:sun_elevation'],
   'cloud_cover_scene_pct':properties['eo:cloud_cover'],'geotransform_gdal':transform.to_gdal(),
   'bounds_utm':target,'crs':'EPSG:32647','pixel_convention':'upper-left corner. pixel centre (x,y) = (462005+10*col,3153995-10*row)',
   'data':{'red':'B04 10 m','green':'B03 10 m','blue':'B02 10 m','swir16':'B11 20 m resampled to 10 m bilinear','scl':'SCL 20 m resampled to 10 m nearest'},
   'earthsearch:boa_offset_applied':properties.get('earthsearch:boa_offset_applied'),
   'notes':'Float32 bottom-of-atmosphere reflectance, no display gamma. Values can exceed 1 for snow. SCL uint8. Raw zero may represent clipped dark values; use SCL==0 for missing coverage.',
   'assets':{k:scene['assets'][k]['href'] for k in bands}}
 def read(k):
  asset=scene['assets'][k]
  cache=Path(scene_id+'_'+k+'.npy')
  if cache.is_file():return np.load(cache)
  if local_only:
   if k=='scl':return None
   raise FileNotFoundError(cache)
  with rio.Env(GDAL_DISABLE_READDIR_ON_OPEN='EMPTY_DIR',GDAL_HTTP_MAX_RETRY=2,GDAL_HTTP_TIMEOUT=35,GDAL_HTTP_RETRY_DELAY=2):
   with rio.open(asset['href']) as src:
    assert src.crs.to_epsg()==32647 and src.res==(asset.get('gsd',20),asset.get('gsd',20))
    w=from_bounds(*target,transform=src.transform)
    assert w.col_off>=0 and w.row_off>=0 and w.col_off+w.width<=src.width and w.row_off+w.height<=src.height
    y=src.read(1,window=w,out_shape=(1600,1600),resampling=Resampling.nearest if k=='scl' else Resampling.bilinear)
    print(k,y.shape,np.percentile(y,[0,1,5,20,50,80,99,100]),flush=True)
    np.save(cache,y)
    return y
 with ThreadPoolExecutor(max_workers=5) as pool:
  dat=dict(zip(bands,pool.map(read,bands)))
 scl=dat['scl']
 if scl is None:
  del dat['scl']
  meta['data'].pop('scl')
  assert scene_id=='S2B_47RMM_20241227_0_L2A'
  counts={2:206399,4:94438,5:140646,6:997,7:39,8:1,11:197480}
  assert sum(counts.values())==800*800
  meta['scl_pct']={k:v/6400 for k,v in counts.items()}
  meta['scl_cloud_pct']=1/6400
  meta['scl_note']='Initial SCL 20 m read provided 800x800 scene statistics only. The SCL raster is not included in this local export.'
  meta['notes']=meta['notes'].split(' SCL')[0]
 else:
  meta['scl_pct']={int(a):float((scl==a).mean()*100) for a in np.unique(scl)}
  meta['scl_cloud_pct']=float(np.isin(scl,[8,9,10]).mean()*100)
 for k in bands:
  if k=='scl':continue
  r=scene['assets'][k]['raster:bands'][0]
  off=0 if meta['earthsearch:boa_offset_applied'] else r.get('offset',0)
  dat[k]=dat[k].astype('float32')*r['scale']+off
  if k=='green' and scl is not None:
   print('Green shadow percentiles',np.percentile(dat[k][scl==2],[2,50,98]))
 np.savez_compressed(prefix+'.tmp.npz', **dat, geotransform=np.array(transform.to_gdal()), epsg=np.int32(32647),scene_id=np.array(scene_id))
 Path(prefix+'.tmp.npz').replace(prefix+'.npz')
 Path(prefix+'.json').write_text(json.dumps(meta,indent=2),encoding='utf-8')
 print(meta['scl_pct'])
if __name__=='__main__':main()

