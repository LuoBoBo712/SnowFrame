// CPU preview. The same strip and caption code that is used on the ESP32.
#include "frame.h"
#include "meili_meta.h"
#include "panel.h"
#include "gallery_time.h"
#include "string.h"
extern "C" int strncmp(const char *a,const char *b,size_t n){
    for(size_t k=0;k<n;++k){
        const unsigned char x=a[k], y=b[k];
        if(x!=y || !x)return int(x)-int(y);
    }
    return 0;
}
namespace {
using namespace snow;
static_assert(Width==480 && Height==480);
alignas(16) Pixel strip[20*480];
alignas(16) unsigned rgba[480*480];
alignas(16) unsigned char pack[WIDE_SIZE],east[meiliSize];
constexpr int day=20802; // 2026-12-15 in China
}
extern "C" __attribute__((export_name("payload")))
unsigned char* payload(){return pack;}
extern "C" __attribute__((export_name("meiliPayload")))
unsigned char* meiliPayload(){return east;}
extern "C" __attribute__((export_name("selectWide")))
int selectGongga(int wide){return snow::selectWide(wide!=0,wide?pack:nullptr);}
extern "C" __attribute__((export_name("selectMeili")))
int selectMeiliView(){return snow::selectMeili(east);}
// Re-evaluate after each model switch. Each summit has its own location and horizon.
extern "C" __attribute__((export_name("lightMinute")))
int lightMinute(int index){
    const auto e=snow::events(day);
    const int second[]={e.morning,e.noon,e.evening,e.first,e.last};
    return (second[index>=0&&index<5?index:0]+30)/60;
}
extern "C" __attribute__((export_name("cycleMs")))
unsigned previewPeriod(){return gallery::cycleMs;}
extern "C" __attribute__((export_name("demoSecond")))
int previewSecond(unsigned elapsedMs){return gallery::demoSecond(day,elapsedMs);}

extern "C" __attribute__((export_name("draw")))
unsigned* draw(float x,float y,float wind,int seconds,int opacity,int clockSeconds){
    using namespace snow;
    View pose{x,y};
    Panel p{day,clockSeconds,Sync::Local,{}};
    p.weather.feed=Feed::Demo;
    p.weather.temp=9;
    p.weather.icon=1;
    p.weather.humidity=68;
    p.weather.wind10=24;
    p.weather.dir=0;
    p.weather.daylight=clockSeconds>=7*3600 && clockSeconds<19*3600;
    p.battery=94;
    prepareLight(day,seconds);
    prepareView(pose,wind);
    if(opacity)preparePanel(p);
    for(int j=0;j<480;j+=20){
        if(!renderColumns(strip,j,20,pose,wind,true,seconds,day,nullptr,opacity==255))__builtin_trap();
        if(opacity)paintPanel(strip,j,20,p,opacity);
        for(int r=0;r<480;++r){
            unsigned* out=rgba+480*r+j;
            for(int i=0;i<20;++i){
                unsigned u=strip[20*r+i],a=u>>11,b=(u>>5)&63,c=u&31;
                out[i]=0xff000000u|((a<<3)|(a>>2))|(((b<<2)|(b>>4))<<8)|(((c<<3)|(c>>2))<<16);
            }
        }
    }
    return rgba;
}

extern "C" __attribute__((export_name("animateLight")))
void animateLight(int enabled){snow::animateSun=enabled!=0;}
