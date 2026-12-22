"""Offline replay of the real input, panel, menu and scene pipeline."""
import os, shutil, subprocess as sp, tempfile
from pathlib import Path
folder=Path(__file__).resolve().parent
root=folder.parent
snow=root/'board/components/snow'
main=root/'board/main'
with tempfile.TemporaryDirectory(prefix='ui53-') as work:
    exe=Path(work)/('ui53.exe' if os.name=='nt' else 'ui53')
    sp.run([os.environ.get('ZIG','zig'),'c++','-std=c++17','-O3','-ffp-contract=off','-fconstexpr-steps=8000000','-UNDEBUG','-DSETTINGS_TEST','-DPANEL_PIE_VERIFY',
            '-I',folder,'-I',snow,'-I',main,folder/'interaction.cpp',main/'settings.cpp',snow/'frame.cpp',snow/'panel.cpp','-o',exe],cwd=work,check=True)
    # Keep the last valid preview until the complete gesture checks pass.
    output=Path(work)/'SnowFrame-UI.mp4'
    with sp.Popen([exe],stdout=sp.PIPE,cwd=root) as gen:
        sp.run(['ffmpeg','-nostdin','-v','error','-y','-f','rawvideo','-pix_fmt','rgb565le','-s','480x480','-r','30','-i','pipe:0','-an','-vcodec','libx264','-pix_fmt','yuv420p','-preset','fast','-crf','12','-movflags','+faststart',output],stdin=gen.stdout,check=True)
        assert gen.wait()==0
    (root/'dist').mkdir(exist_ok=True)
    shutil.copyfile(output,root/'dist'/output.name)
