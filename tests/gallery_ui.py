"""Build the headless settings, player and gallery regression and export menu PNGs."""
import os, subprocess as sp
from pathlib import Path
from zig_util import zig_binary
tests=Path(__file__).resolve().parent
snow=tests.parent/'board/components/snow'
main=tests.parent/'board/main'
out=tests/'gallery-build'
out.mkdir(exist_ok=True)
exe=out/('gallery.exe' if os.name=='nt' else 'gallery')
env=dict(os.environ,ZIG_LOCAL_CACHE_DIR=str(out/'zig-cache'))
sp.run([zig_binary(),'c++','-std=c++17','-DSETTINGS_TEST','-UNDEBUG','-O2',
        '-I',tests,'-I',snow,'-I',main,tests/'settings.cpp',main/'settings.cpp',
        '-o',exe],cwd=out,env=env,check=True)
# Keep old PPM files produced by a different picker revision out of this run.
screens=out/'public58'
screens.mkdir(exist_ok=True)
report=sp.check_output([exe],cwd=screens,text=True)
# Supply the SDK include names locally. gallery_scene.cpp provides
# the mock definitions before including the real gallery implementation.
stubs=out/'esp-stubs'
stubs.mkdir(exist_ok=True)
for name in ('esp_timer.h','esp_log.h'):
    (stubs/name).write_text('// See tests/gallery_scene.cpp\n',encoding='ascii')
scene=out/('gallery-scene.exe' if os.name=='nt' else 'gallery-scene')
sp.run([zig_binary(),'c++','-std=c++17','-UNDEBUG','-O2',
        '-I',stubs,'-I',tests,'-I',snow,'-I',main,tests/'gallery_scene.cpp',
        '-o',scene],cwd=out,env=env,check=True)
report+=sp.check_output([scene],cwd=out,text=True)
for file in [*sorted(screens.glob('gallery-*.ppm')),*sorted(screens.glob('settings-playlist*.ppm')),*sorted(screens.glob('settings-mode-*.ppm')),screens/'settings-idle.ppm',screens/'settings-music.ppm',screens/'settings-music-seek.ppm']:
    sp.run(['ffmpeg','-v','error','-y','-i',file,'-frames:v','1','-update','1',
        tests/file.with_suffix('.png').name],check=True)
(tests/'gallery.log').write_text(report,encoding='utf8')
print(report,end='')
