// Desktop-only regression of the installed dynamic catalogue vs. the 31
// independent native reference renders. No device, card or serial operations.
#include "../board/components/snow/frame.cpp"
#include "../board/main/gallery_time.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>
#include <cstdlib>
#include <cstring>
using namespace snow;
namespace {
alignas(16) unsigned char pack[2000000],meili[2000000];
alignas(16) Pixel pixels[Width*Height];
unsigned loops=0;
void year(){
    for(int d=20454;d<20454+366;++d){
        int t=gallery::demoSecond(d,0), wraps=0;
        for(int ms=20;ms<=30000;ms+=20){
            int s=gallery::demoSecond(d,unsigned(ms));
            assert(0<=s&&s<86400);
            assert((s+86400-t)%86400<=600);
            wraps+=s<t;
            t=s;
        }
        assert(wraps==1&&t==gallery::demoSecond(d,0));
        ++loops;
    }
}
}
int main(int argc,char** argv){
    assert(argc==2);
    assert(!selectWorld(3,pack) && !selectWorld(32,pack) && !selectWorld(4,nullptr));
    FILE *builtin=fopen("board/main/MEILI30.BIN","rb");
    assert(builtin && fread(meili,meiliSize,1,builtin)==1);
    fclose(builtin);
    for(int scene=0;scene<32;scene++){
        if(scene==3)continue;
        assert(selectMeili(meili) && !worldPack && !currentWorld);
        if(scene!=2){
            char path[64];
            if(scene>=4)snprintf(path,sizeof path,"scenes/W%02d.BIN",scene);
            else strcpy(path,scene?"scenes/GRWIDE.BIN":"scenes/GRCLOSE.BIN");
            FILE *f=fopen(path,"rb");
            assert(f);
            size_t n=fread(pack,1,sizeof pack,f);
            fclose(f);
            if(scene>=4){
                const auto& entry=worlds[scene-4];
                assert(n==entry.size && selectWorld(scene,pack) && siteIndex()==unsigned(scene));
                for(int sec: {1,43200,86399}){
                    int day=20802,s=sec;
                    siteTime(day,s);
                    assert(s>=0 && s<86400 && (day-20802)*86400+s-sec==entry.offsetSeconds-28800);
                }
            }else{
                assert(n==(scene?wideSize:closeSize));
                assert(scene?selectWide(true,pack):selectClose(pack));
            }
        }
        assert(pairCount<=240000);
        year();
        int samples=0;
        assert(scanf("%d",&samples)==1 && samples==10);
        for(int i=0;i<samples;i++){
            int day,second,tilt;
            assert(scanf("%d%d%d",&day,&second,&tilt)==3);
            View pose{float(tilt),float(tilt)};
            prepareLight(day,second);
            prepareView(pose,0);
            render(pixels,pose,0,true,second,day);
            char name[1024];
            snprintf(name,sizeof name,"%s/%02d-%02d.raw",argv[1],scene,i);
            FILE *out=fopen(name,"wb");
            assert(out && fwrite(pixels,sizeof pixels,1,out)==1);
            fclose(out);
        }
    }
    assert(loops==366*31);
    printf("31 cameras x 366 dates x 1500 steps, %u complete 30 s loops\n",loops);
}
