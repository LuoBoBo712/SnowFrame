"""A silent 15 s offline preview of the east face at sunrise, 30 frames/s."""
from projection import *
TOOLS.mkdir(exist_ok=True)
exe=TOOLS/('sunrise.exe' if os.name=='nt' else 'sunrise')
env=dict(os.environ,ZIG_LOCAL_CACHE_DIR=str(TOOLS/'zig-cache'))
sp.run([zig_binary(),'c++','-std=c++17','-I',SNOW,'-O3',TESTS/'sunrise.cpp',SNOW/'frame.cpp','-o',exe],check=True,env=env)
os.environ['MEILI_PACK']=str(TESTS.parent/'MEILI30.BIN')
out=TESTS.parent/'Meili-Sunrise.mp4'
with sp.Popen([exe],stdout=sp.PIPE) as source:
    sp.run(['ffmpeg','-y','-v','error','-f','rawvideo','-pixel_format','rgb24','-video_size','480x480','-framerate','30','-i','-','-an','-c:v','libx264','-preset','fast','-crf','14','-pix_fmt','yuv420p','-movflags','+faststart',out],stdin=source.stdout,check=True)
    assert source.wait()==0
meta=json.loads(sp.check_output(['ffprobe','-v','error','-count_frames','-show_entries','stream=codec_name,width,height,nb_read_frames,duration','-of','json',out]))
streams=meta['streams']
assert len(streams)==1 and streams[0]['width']==streams[0]['height']==480 and streams[0]['nb_read_frames']=='450'
print(streams[0])
