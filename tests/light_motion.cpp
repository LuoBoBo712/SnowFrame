// Offline. Emit exactly one RGB565-derived frame per 30 Hz sample, followed
// by a sentinel frame at 30 s so the caller can test the actual loop seam.
#define main stills_driver
#include "projection.cpp"
#undef main
#include "../board/main/gallery_time.h"

int main(){
#ifdef _WIN32
    if(_setmode(_fileno(stdout),_O_BINARY)==-1)fail("binary stdout");
#endif
    if(!loadEast())fail("selectMeili");
    day=20802;
    fog=false;
    const auto events=snow::events(day);
    std::printf("%d %d %d\n",events.first,events.noon,events.last);
    for(int i=0;i<=900;++i){
        const int ms=i*1000/30;
        second=gallery::demoSecond(day,ms);
        if(second<0 || second>=86400 || gallery::demoSecond(day,30000+ms)!=second)
            fail("invalid demo time or wrong period");
        draw(front,{0,0},0,false);
        std::copy_n(front,count,frame);
        expand();
        std::printf("%d %d\n",ms,second);
        if(std::fwrite(rgb,1,sizeof rgb,stdout)!=sizeof rgb)fail("RGB pipe");
    }
}
