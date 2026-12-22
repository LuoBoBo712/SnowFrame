"""A silent 30 s offline demo of the 30 s lighting cycle, 30 frames/s."""
from projection import *
TOOLS.mkdir(exist_ok=True)
exe=TOOLS/('three_scenes.exe' if os.name=='nt' else 'three_scenes')
env=dict(os.environ,ZIG_LOCAL_CACHE_DIR=str(TOOLS/'zig-cache'))
sp.run([zig_binary(),'c++','-std=c++17','-I',SNOW,'-O3',TESTS/'three_scenes.cpp',SNOW/'frame.cpp','-o',exe],check=True,env=env)
os.environ['MEILI_PACK']=str(TESTS.parent/'board/main/MEILI30.BIN')
os.environ['CLOSE_PACK']=str(TESTS.parent/'board/main/GGCLOSE.BIN')
root=TESTS.parent
target=root/'dist/Three-Scenes-30s.mp4'
target.parent.mkdir(exist_ok=True)
import tempfile
with tempfile.TemporaryDirectory(dir=TOOLS) as tmp:
    args=[]
    for ident in [2,0,1]:
        clip=Path(tmp)/f'clip{ident}.mp4'
        with sp.Popen([exe,str(ident)],cwd=root,stdout=sp.PIPE) as src:
            sp.run(['ffmpeg','-y','-v','error','-f','rawvideo','-pixel_format','rgb24','-video_size','480x480','-framerate','30','-i','-','-an','-c:v','libx264','-preset','veryfast','-crf','11','-pix_fmt','yuv420p',clip],stdin=src.stdout,check=True)
            assert src.wait()==0
        args+=['-i',clip]
    sp.run(['ffmpeg','-v','error','-y',*args,'-filter_complex','hstack=inputs=3','-an','-c:v','libx264','-crf','15','-pix_fmt','yuv420p','-movflags','+faststart',target],check=True)
check=json.loads(sp.check_output(['ffprobe','-v','error','-count_frames','-show_entries','stream=codec_name,width,height,nb_read_frames,duration','-of','json',target]))['streams']
assert len(check)==1 and check[0]['nb_read_frames']=='900' and float(check[0]['duration'])==30 and check[0]['width']==1440 and check[0]['height']==480
print(check)
