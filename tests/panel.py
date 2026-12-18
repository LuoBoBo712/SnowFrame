"""Render board clock/weather previews with Zig and FFmpeg, offline."""
from pathlib import Path
import os, sys, subprocess as sp
pie="--pie" in sys.argv
from projection import zig_binary
tests=Path(__file__).resolve().parent
snow=tests.parent/'board/components/snow'
main=tests.parent/'board/main'
out=tests/('panel-build-pie' if pie else 'panel-build')
out.mkdir(exist_ok=True)
exe=out/('panel.exe' if os.name=='nt' else 'panel')
env=dict(os.environ,ZIG_LOCAL_CACHE_DIR=str(out/'zig-cache'))
sp.run([zig_binary(),'c++','-O2','-UNDEBUG','-std=c++17','-DSETTINGS_TEST', *(['-DPANEL_PIE_VERIFY'] if pie else []),
        '-I',tests,'-I',snow,'-I',main,tests/'panel.cpp',main/'settings.cpp',
        snow/'frame.cpp','-o',exe],cwd=out,env=env,check=True)
result=sp.check_output([exe],cwd=out,text=True)
for kind in [] if pie else ['close','online','cached','offline','thunder','battery']:
    name='panel-'+kind
    sp.run(['ffmpeg','-v','error','-y','-i',out/(name+'.ppm'),'-frames:v','1','-update','1',
            tests/(name+'.png')],check=True)
(tests/('panel-pie.log' if pie else 'panel.log')).write_text(result,encoding='utf8')
print(result,end='')
