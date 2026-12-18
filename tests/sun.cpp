// Run on a PC with: zig c++ -std=c++17 -O2 -UNDEBUG -Iboard/components/snow tests/sun.cpp -o sun
// Include the actual renderer once to inspect its internal RGB565 palettes.
#include "frame.cpp"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
using namespace snow;

static int warm(const Pixel* p){
    int n=0;
    for(int i=0;i<InkCount;i++){
        // Sunset pink in the winter diffuse key can be redder than blue
        // while green is below blue. Require golden hue in RGB565.
        int r=p[i]>>11,g=(p[i]>>5)&63,b=p[i]&31;
        n+=r>=13 && r>b+2 && g*31>b*63;
    }
    return n;
}
static int difference(const Pixel* a,const Pixel* b){
    int d=0;
    for(int i=0;i<InkCount;i++){
        int r=(a[i]>>11)-(b[i]>>11);
        int g=((a[i]>>5)&63)-((b[i]>>5)&63);
        int blue=(a[i]&31)-(b[i]&31);
        if(8*abs(r)>d)d=8*abs(r);
        if(4*abs(g)>d)d=4*abs(g);
        if(8*abs(blue)>d)d=8*abs(blue);
    }
    return d;
}
static Pixel previous[InkCount],skyBefore[272];
static void checkNight(int day){
    prepareLight(day,86399);
    memcpy(previous,color,sizeof previous);
    memcpy(skyBefore,skyLight,sizeof skyBefore);
    prepareLight(day+1,0);
    assert(!memcmp(color,previous,sizeof previous));
    assert(!memcmp(skyLight,skyBefore,sizeof skyBefore));
    assert(warm(color)==0);
}
static int at(int day,int sec){
    prepareLight(day,sec);
    return warm(color);
}
static double luma(Pixel p){
    return .2126*8*(p>>11)+.7152*4*((p>>5)&63)+.0722*8*(p&31);
}
static void checkDirection(){
    // True bearing to Gongga is 55.423 degrees. The south-facing edge
    // descends to screen right. Compare the first eight rows under each
    // outward-facing ridge against the same pixels in the unlit plate.
    constexpr int day=20804;
    prepareLight(day,0);
    memcpy(previous,color,sizeof previous);
    const int times[]={43200,events(day).noon,52200};
    for(int sec:times){
        const auto s=sunAt(day,sec);
        assert(s.az>160 && s.az<203 && s.el>33 && s.el<38);
        if(sec==times[1])assert(fabs(s.az-180)<.01);
        prepareLight(day,sec);
        double left=0,right=0;
        int nl=0,nr=0;
        auto front=[](int x){
            unsigned index=0;
            int edge=Height;
            for(int b=0;b<Planes;b++){
                auto e=strips[b*PlateWidth+x];
                if(int(e&1023)<edge){index=e;edge=e&1023;}
            }
            return index;
        };
        for(int x=86;x<450;x++){
            int slope=int(front(x+4)&1023)-int(front(x-4)&1023);
            if(abs(slope)<4)continue;
            int y0=front(x)&1023;
            for(int y=y0;y<y0+8;++y){
                int i=0;
                for(int b=0;b<Planes;b++){
                    auto e=strips[b*PlateWidth+x];
                    if(int(e&1023)<=y){i=ink[(e>>10)+y-(e&1023)];break;}
                }
                double ratio=luma(color[i])/fmax(10.,luma(previous[i]));
                if(slope>0){right+=ratio;++nr;}
                else{left+=ratio;++nl;}
            }
        }
        assert(nl && nr && right/nr>1.2*left/nl);
        printf("CST seconds %d  az/el %.3f %.3f  right/left ridge gain %.3f\n",
               sec,s.az,s.el,(right/nr)/(left/nl));
    }
}
static void checkYear(){
    // Sample the current terrain crossing on both sides of each day.
    // The view faces northeast. Check that no beam survives past the
    // terrain contact in either direction.
    for(int day=20804;day<20804+365;++day){
        const auto e=events(day);
        assert(e.first<e.rise && e.rise<e.noon && e.noon<e.set && e.set<e.last);
        assert(at(day,e.first-10)==0);
        assert(at(day,e.last+10)==0);
        assert(at(day,int(crossing(day,true,0)+.5))>0);
        assert(at(day,e.evening)>0);
        checkNight(day);
    }
}
static void checkDay(int day){
    const auto e=events(day);
    prepareLight(day,0);
    int changes=0,maxStep=0,maxTime=0;
    for(int t=10;t<86400;t+=10){
        memcpy(previous,color,sizeof previous);
        prepareLight(day,t);
        if(memcmp(previous,color,sizeof previous)){
            changes++;
            int d=difference(previous,color);
            if(d>maxStep){maxStep=d;maxTime=t;}
        }
    }
    const auto end=sunAt(day,e.last);
    const int top=at(day,int(crossing(day,true,0)+.5));
    const int lower=at(day,e.evening);
    const int slope=at(day,int(crossing(day,true,4)+.5));
    printf("day %d  first/noon/last %d %d %d  last az/el %.3f %.3f  "
           "golden colors 0/1.5/4 deg %d %d %d  changed %d/8640  max step %d at %d\n",
           day,e.first,e.noon,e.last,end.az,end.el,top,lower,slope,changes,maxStep,maxTime);
    assert(top<lower && lower<slope);
    assert(maxStep<=24 && changes<750);
}
int main(){
    // PyEphem, pressure=0, center crossing -0.833 deg, CST UTC+8,
    // 29.59521 N, 101.87889 E. Compare only standard rise/transit/set,
    // not our summit-specific refraction and terrain model.
    const int ephemeris[][4]={
        {20804,28849,47306,65761},{20809,29012,47454,65897},
        {20900,26013,47952,69918},{20990,22368,47651,72935},
        {21084,25262,47101,68914}
    };
    printf("twilight to night step: %d, midnight step: ",difference(keys+15*InkCount,keys));
    checkNight(20804);
    printf("%d\n",difference(previous,color));
    checkDirection();
    checkYear();
    for(const auto& ref:ephemeris){
        const auto e=events(ref[0]);
        assert(abs(e.rise-ref[1])<=10 && abs(e.noon-ref[2])<=10 && abs(e.set-ref[3])<=10);
        checkDay(ref[0]);
    }
    puts("365 days of terrain contacts and 5 full 10-second sweeps passed.");
}
