"""Fetch the original Copernicus tile, validate its provenance, crop on the native pixel grid."""
from pathlib import Path
import hashlib
import json
import tempfile
import urllib.request
import rasterio
from rasterio.windows import Window

here = Path(__file__).resolve().parent
meta = json.loads((here/"meili_glo30.source.json").read_text("utf8"))
src = meta["source_url"]
if not src.startswith("https://copernicus-dem-30m.s3.eu-central-1.amazonaws.com/"):
    raise ValueError("Unrecognized DEM endpoint")
dest = here/"meili_glo30.tif"
if dest.exists():
    raise FileExistsError(dest)
with tempfile.TemporaryDirectory() as tmp:
    tile = Path(tmp)/"tile.tif"
    urllib.request.urlretrieve(src, tile)
    if hashlib.sha256(tile.read_bytes()).hexdigest() != meta["source_sha256"]:
        raise ValueError("DEM tile changed")
    with rasterio.open(tile) as ds:
        row, col = ds.index(98.44, 28.78)
        win = Window(col, row, 1801, 2269)
        data = ds.read(1, window=win)
        if data.shape != (2269,1801) or abs(data.max()-6636.888) > .02:
            raise ValueError("Unexpected DEM extent")
        with rasterio.open(dest, "w", driver="GTiff", width=1801, height=2269,
                crs=ds.crs, transform=ds.window_transform(win), dtype=data.dtype,
                count=1, compress="deflate") as out:
            out.write(data, 1)
print(dest)
