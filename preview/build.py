"""Build a self-contained browser preview from the snow component, without accessing a board."""
import argparse,base64,hashlib,os,re,shutil,subprocess
from pathlib import Path
here=Path(__file__).resolve().parent
cli=argparse.ArgumentParser()
cli.add_argument('source',type=Path,help='Project root or the directory containing frame.cpp')
cli.add_argument('-o','--output',type=Path,default=here.parent/'dist/SnowFrame-Preview.html')
cli.add_argument('--zig',default=os.getenv('ZIG') or shutil.which('zig') or 'zig')
args=cli.parse_args()
src=args.source.resolve()
if not (src/'frame.cpp').exists():src=src/'board/components/snow'
assert all((src/f).exists() for f in ('frame.cpp','panel.cpp')),src
main=src.parent.parent/'main'
def checked_pack(meta,filename):
    # Refuse mismatched data before populating fixed-size Wasm buffers.
    header=(main/f'{meta}_meta.h').read_text(encoding='utf8')
    size=re.search(rf'{meta}Size\s*=\s*(\d+)',header)
    digest=re.search(rf'{meta}SHA\[32\]\s*=\s*\{{([^}}]+)\}}',header)
    data=(main/filename).read_bytes()
    if not (size and digest and int(size[1])==len(data)
            and bytes(map(int,digest[1].split(',')))==hashlib.sha256(data).digest()):
        raise ValueError(f'{filename} does not match {meta}_meta.h')
    return data

assets=[('%%WIDE%%',checked_pack('wide','GGINSTALL.BIN')),
        ('%%CLOSE%%',checked_pack('close','GGCLOSE.BIN')),
        ('%%EAST%%',checked_pack('meili','MEILI30.BIN'))]
env=dict(os.environ,ZIG_LOCAL_CACHE_DIR=str(here/'tmp/zig'),ZIG_GLOBAL_CACHE_DIR=str(here/'tmp/zig-global'),TMP=str(here/'tmp'),TEMP=str(here/'tmp'))
(here/'tmp').mkdir(exist_ok=True)
binary=here/'tmp/scene.wasm'
subprocess.run([args.zig,'c++','-target','wasm32-freestanding','-std=c++17','-DNDEBUG','-DSNOW_SIZE=480','-O3','-fno-exceptions','-fno-rtti','-nostdlib','-fno-threadsafe-statics','-mbulk-memory','-I',here,'-I',src,'-I',main,'-ffp-contract=off','-fconstexpr-steps=8000000',here/'bridge.cpp',src/'frame.cpp',src/'panel.cpp','-Wl,--no-entry','-Wl,--export-memory','-Wl,--strip-all','-Wl,-z,stack-size=131072','-o',binary],cwd=here,env=env,check=True)
content=(here/'shell.html').read_text(encoding='utf8')
assets.append(('%%SCENE%%',binary.read_bytes()))
for marker,data in assets:
    if content.count(marker)!=1:raise ValueError(marker)
    content=content.replace(marker,base64.b64encode(data).decode('ascii'))
if re.search(r'%%[A-Za-z0-9-]+%%',content):raise ValueError('Unknown resource marker')
args.output.parent.mkdir(parents=True,exist_ok=True)
args.output.write_text(content,encoding='utf8')
print(args.output,binary.stat().st_size,args.output.stat().st_size)
