from pathlib import Path
import subprocess as sp
from tempfile import TemporaryDirectory
import shutil,os
root=Path(__file__).resolve().parent
exe=root/'projection'/('projection.exe' if os.name=='nt' else 'projection')
os.environ['MEILI_PACK']=str(root.parent/'MEILI30.BIN')
for name,second in [('rise',27240),('blush',27660),('fade',28560),('day',36120),('amber',30720),('rim',29340),('dawn',30240),('dusk',66240),('night',79200),('noon',48240),('early',29940)]:
    with TemporaryDirectory(dir=root) as d:
        sp.run([str(exe),'--meili','--day','20802','--second',str(second)],cwd=d,check=True,stdout=sp.DEVNULL)
        sp.run([shutil.which('ffmpeg'),'-v','error','-y','-i','pose-04.ppm','-frames:v','1','-update','1',str(root/('meili-'+name+'.png'))],cwd=d,check=True)
        print('81 poses passed',name,second)
