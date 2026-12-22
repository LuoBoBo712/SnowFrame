// Exercise the exact display code with optical and motion controls held fixed.
#define main stills_driver
#include "projection.cpp"
#undef main
#include "../board/main/gallery_time.h"
#include "../board/main/wide_meta.h"

static int demoTime(int sec) {
    // First demo frame whose simulated clock has reached sec.
    int lo=0,hi=0;
    while(hi<900 && gallery::demoSecond(day,hi*1000/30)<sec) hi+=30;
    if(gallery::demoSecond(day,0)>sec || hi>=900)return -1;
    lo=hi>30?hi-30:0;
    while(lo<hi){
        int mid=(lo+hi)/2;
        if(gallery::demoSecond(day,mid*1000/30)<sec)lo=mid+1;
        else hi=mid;
    }
    return hi*1000/30;
}
int main(){
#ifdef _WIN32
    if(_setmode(_fileno(stdout),_O_BINARY)==-1)fail("binary stdout");
#endif
    alignas(16) static unsigned char far[wideSize];
    auto f=std::fopen("board/main/GGINSTALL.BIN","rb");
    if(!f || std::fread(far,1,sizeof far,f)!=sizeof far || std::fgetc(f)!=EOF)
        fail("invalid wide pack");
    std::fclose(f);
    fog=false;
    for(int scene: {2,0,1}){
        if(scene==2?!loadEast():(scene==1?!snow::selectWide(true,far):!loadClose()))
            fail("scene selection");
        for(int date: {20802,20900,20990}){
            day=date;
            const auto e=snow::events(day);
            const int t=e.first;
            const int times[]={t-2250,t-1800,t-1500,t-1350,t-1200,t-1050,t-900,
                t-750,t-600,t-450,t-300,t-180,t-90,t,t+440,
                int(snow::crossing(day,false,0)+.5),e.morning,e.morning+730};
            for(bool demo: {false,true}){
                snow::animateSun=demo;
                std::printf("%d %d %d %d %d %zu\n",scene,date,int(demo),t,e.morning,
                            sizeof(times)/sizeof(*times));
                for(int target: times){
                    const int ms=demoTime(target);
                    second=demo && ms>=0?gallery::demoSecond(day,ms):target;
                    draw(front,{0,0},0,false);
                    std::copy_n(front,count,frame);
                    expand();
                    std::printf("%d %d %d\n",target,second,ms);
                    if(std::fwrite(rgb,1,sizeof rgb,stdout)!=sizeof rgb)fail("RGB output");
                }
            }
        }
    }
}
