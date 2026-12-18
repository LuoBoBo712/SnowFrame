"""Build a self-contained browser preview from the snow component, without accessing a board."""
import argparse,base64,os,shutil,subprocess
from pathlib import Path
here=Path(__file__).resolve().parent
cli=argparse.ArgumentParser()
cli.add_argument('source',type=Path,help='Project root or the directory containing frame.cpp')
cli.add_argument('-o','--output',type=Path,default=here.parent/'Meili-Gallery.html')
cli.add_argument('--zig',default=os.getenv('ZIG') or shutil.which('zig') or 'zig')
args=cli.parse_args()
src=args.source.resolve()
if not (src/'frame.cpp').exists():src=src/'board/components/snow'
assert all((src/f).exists() for f in ('frame.cpp','panel.cpp')),src
main=src.parent.parent/'main'
payload=(main/'GGINSTALL.BIN').read_bytes()
assert len(payload)>0
env=dict(os.environ,ZIG_LOCAL_CACHE_DIR=str(here/'tmp/zig'),ZIG_GLOBAL_CACHE_DIR=str(here/'tmp/zig-global'),TMP=str(here/'tmp'),TEMP=str(here/'tmp'))
(here/'tmp').mkdir(exist_ok=True)
binary=here/'tmp/scene.wasm'
subprocess.run([args.zig,'c++','-target','wasm32-freestanding','-std=c++17','-DNDEBUG','-DSNOW_SIZE=480','-O3','-fno-exceptions','-fno-rtti','-nostdlib','-fno-threadsafe-statics','-mbulk-memory','-I',here,'-I',src,'-I',main,'-DWIDE_SIZE='+str(len(payload)),here/'bridge.cpp',src/'frame.cpp',src/'panel.cpp','-Wl,--no-entry','-Wl,--export-memory','-Wl,--strip-all','-Wl,-z,stack-size=131072','-o',binary],cwd=here,env=env,check=True)
content=(here/'shell.html').read_text(encoding='utf8')
assets=[('%%SCENE%%',binary.read_bytes()),('%%WIDE%%',payload),('%%EAST%%',(main/'MEILI30.BIN').read_bytes())]
for state in ['meili','near','far','demo-on','demo-off','meili-demo-on','meili-demo-off']:
    assets.append(('%%'+state+'%%',(main.parent.parent/'tests'/('gallery-'+state+'.png')).read_bytes()))
for marker,data in assets:
    assert content.count(marker)==1
    content=content.replace(marker,base64.b64encode(data).decode('ascii'))
args.output.write_text(content,encoding='utf8')
print(args.output,binary.stat().st_size,args.output.stat().st_size)
