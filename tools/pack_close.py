"""Losslessly export the V0.43 close plate from the original integer tables."""
from pathlib import Path
import re, struct, hashlib
root = Path(__file__).resolve().parents[1]
snow = root/'board/components/snow'
main = root/'board/main'

def unpack(file, name, fmt, n):
    m = re.search(r'\b'+name+r'\[\]=\{([^}]+)\}', (snow/file).read_text('utf8'))
    if not m:
        raise ValueError(name)
    values = [int(t) for t in re.findall(r'\d+', m[1])]
    if len(values) != n:
        raise ValueError((name, len(values)))
    return struct.pack(f'<{n}{fmt}', *values)

def pack():
    texels, swatches = 202750, 6144
    blob = bytearray(struct.pack('<8s6I', b'GGCLOSE\0', 1, 37, 560, 40, texels, swatches))
    lines = ['#pragma once','// Lossless V0.43 near plate. All offsets in bytes.']
    for file, key, fmt, count in [('parallax.inc','strips','I',37*560),
            ('parallax.inc','ink','H',texels), ('parallax.inc','keys','H',51*swatches),
            ('sprites.inc','daily','H',8*272)]:
        blob += bytes(-len(blob)%16)
        lines.append(f'inline constexpr unsigned close_{key}={len(blob)};')
        blob += unpack(file,key,fmt,count)
    digest = hashlib.sha256(blob)
    lines.append(f'inline constexpr unsigned closeSize={len(blob)},closeTexels={texels},closeSwatches={swatches};')
    lines.append('inline constexpr unsigned char closeSHA[32]={'+','.join(map(str,digest.digest()))+'};')
    (main/'GGCLOSE.BIN').write_bytes(blob)
    (root/'GGCLOSE.BIN').write_bytes(blob)
    (main/'close_meta.h').write_text('\n'.join(lines)+'\n','ascii')
    print(len(blob),digest.hexdigest())
if __name__=='__main__':
    pack()
