// Offline UI tests. No network, RTC, storage, audio or device drivers.
#include "settings_host.h"
#include "settings.h"
#include "music.h"
#include "../board/components/snow/panel.cpp" // test atlas bounds in the same translation unit
#include <algorithm>
#include <vector>
namespace music {
Status status(){ return {}; }
void post(Command,int){ assert(false); }
}
using namespace snow;
using Image=std::vector<Pixel>;
constexpr int count=Width*Height;
int maxCommands=0,peakStrip=0;
void paint(Pixel* p,int x,int n,const Panel& info,int alpha){
    paintPanel(p,x,n,info,alpha);
    if(alpha)prefs::paint(p,x,n); // same settings button pass as the device
}
void check(const Panel& info,const char* name=nullptr,int alpha=255){
    Image base(count),whole;
    prepareLight(info.day,info.second);
    render(base.data(),{},0,true,info.second,info.day);
    whole=base;
    paint(whole.data(),0,Width,info,alpha);
    // The whole image is the reference path, without precalculated taps or
    // cached glyphs. The 24 production strips below must be identical.
    preparePanel(info);
#ifdef PANEL_PIE_VERIFY
    assert(panel_pie::ready);
#endif
    assert(captions.ready && captions.matches(info));
    int total=0;
    for(int used:captions.sizes){total+=used;peakStrip=std::max(peakStrip,used);}
    maxCommands=std::max(maxCommands,total);
    constexpr int n=20;
    for(int x=0;x<Width;x+=n){
#ifdef PANEL_PIE_VERIFY
        alignas(16) Pixel storage[Height*20+16];
        assert(n<=20);
        std::fill_n(storage,Height*n+16,0x52aa);
        Pixel *p=storage+8;
#else
        Image part(Height*n+2,0x52aa);
        Pixel *p=part.data()+1;
#endif
        for(int y=0;y<Height;++y)std::copy_n(&base[y*Width+x],n,p+y*n);
        paint(p,x,n,info,alpha);
        assert(p[-1]==0x52aa && p[Height*n]==0x52aa);
        for(int y=0;y<Height;++y)
            assert(std::equal(p+y*n,p+(y+1)*n,&whole[y*Width+x]));
    }
    if(!alpha)assert(whole==base);
    for(int y=0;y<Height;y++)for(int x=0;x<Width;x++){
        if(x<5||x>=475||y<5||y>=475)
            assert(whole[y*Width+x]==base[y*Width+x]);
    }
    if(!name)return;
    FILE* f=std::fopen(name,"wb");assert(f);
    std::fprintf(f,"P6\n%d %d\n255\n",Width,Height);
    for(Pixel p:whole){
        unsigned r=p>>11,g=(p>>5)&63,b=p&31;
        std::fputc((r<<3)|(r>>2),f);std::fputc((g<<2)|(g>>4),f);std::fputc((b<<3)|(b>>2),f);
    }
    assert(std::fclose(f)==0);
}
void checkClip(){
    const int day=20804,second=62820;
    prepareLight(day,second);
    for(int i=-4;i<=4;++i)for(int j=-4;j<=4;++j){
        View v{i*.25f,j*.25f};
        float breeze=(i-j)*.125f;
        prepareView(v,breeze);
        for(int x=0;x<480;x+=20){
            Image a(20*480),b(20*480,0x1234);
            assert(renderColumns(a.data(),x,20,v,breeze,true,second,day));
            assert(renderColumns(b.data(),x,20,v,breeze,true,second,day,nullptr,true));
            assert(std::equal(a.data(),a.data()+weatherFooter*20,b.data()));
        }
    }
    puts("PASS exact cropping in 81 views above the weather footer.");
}
int main(){
    checkClip();
    // Offline reference composition. Never use these sample values as live data.
    Panel demo{20802,63180,Sync::Local,{}};
    demo.battery=94;
    Weather& example=demo.weather;
    example.feed=Feed::Demo;example.temp=9;example.humidity=68;
    example.icon=1;example.dir=0;example.wind10=24;example.daylight=1;
    check(demo,"panel-close.ppm");

    unsigned prev=0;
    for(auto g:glyphs){
        assert(g.key>prev);prev=g.key;
        assert(g.offset+(g.w*g.h+1)/2<=sizeof(masks));
    }
    for(unsigned i=0;i<13;i++)assert(find(4*65536u+i));
    for(auto cp:U"雾雷雨冰雹冻雨杭州当地暂无天气下拉配网查看天气等待校时0123456789%-")if(cp)assert(find(2*65536u+cp));
    for(auto cp:U"Open-Meteo Windy 0123456789:默认城市缓存已联网校时离线时间")if(cp)assert(find(3*65536u+cp));
    Canvas c{nullptr,0,0,255};
    assert(336-c.text("100%",2,0,0,white,false)-21>=255);
    assert(c.text("东北风 150.0 m/s",3,0,0,white,false)<px(299-190)-20);
    assert(c.text("-100°",1,px(58),0,white,false)+px(5)+c.text("雨夹雪",2,0,0,white,false)<px(190));
    assert(c.text("Open-Meteo  23:45  缓存",3,px(22),0,white,false)<px(299)-c.text("已联网校时",3,0,0,white,false));
    Text bounded;
    for(int i=0;i<100;++i)bounded.append("ABC").num(-100).time(1439);
    assert(bounded.n==sizeof(bounded.buf)-1 && bounded.buf[bounded.n]==0);
    Touch tap;
    tap.sample(true,240,225,0);tap.sample(false,240,225,110);
    assert(tap.alpha(360)==255 && tap.alpha(12110)==0);

    // Hangzhou Open-Meteo sample, 2026-12-17 16:45 UTC+8. A desktop
    // fixture only. No weather values are compiled into the application.
    Panel panel{20804,60300,Sync::Online,{}};
    assert(panel.battery==-1&&!panel.external);
    Weather& w=panel.weather;
    w.feed=Feed::Forecast;w.temp=6;w.humidity=74;w.wind10=3;
    w.icon=0;w.dir=2;w.daylight=1;w.issued=1005;w.connected=true;
    panel.battery=78;
    check(panel,"panel-online.ppm");
    panel.second+=59;
    assert(captions.matches(panel));
    check(panel,nullptr,1);
    panel.second+=1;
    assert(!captions.matches(panel));
    check(panel,nullptr,193);
    panel.day++;
    assert(!captions.matches(panel));
    check(panel,nullptr,249);
    panel.day--;panel.second-=60;
    w.feed=Feed::Cached;w.connected=false;w.fallback=true;panel.sync=Sync::Hold;
    panel.second+=6*60;
    panel.external=true;
    // Independent offline sample using the cached Hangzhou reading at
    // 17:30 local and the power reading observed at the USB test.
    panel.second=17*3600+42*60;
    panel.battery=94;
    w.issued=1050;w.temp=6;w.dir=1;w.wind10=1;w.daylight=0;w.humidity=77;
    check(panel,"panel-cached.ppm");
    for(int a:{16,63,126,199,254,256})check(panel,nullptr,a);
    w.temp++;
    assert(!captions.matches(panel));
    check(panel);
    panel.battery=-1;
    w=Weather{};panel.sync=Sync::Waiting;panel.second=65040;
    check(panel,"panel-offline.ppm");
    w.connected=true;check(panel);
    panel.sync=Sync::Online;w.feed=Feed::Forecast;w.issued=1080;
    w.daylight=1;w.dir=7;w.icon=9;w.wind10=108;w.temp=-13;w.humidity=100;
    std::strcpy(w.city,"San Francisco");
    panel.battery=100;
    check(panel,"panel-thunder.ppm");
    std::strcpy(w.city,"WWWWWWWWWWWWWWWWW");
    w.temp=-100;w.wind10=1500;
    for(int icon=-1;icon<=12;icon++){
        w.icon=icon;check(panel);
    }
    check(panel,nullptr,125);check(panel,nullptr,0);
    // Battery changes must invalidate the cache within the same minute.
    // Check 0 separately from an absent gauge. No changes on the summit
    // or on the gear. External power is independent of charge level.
    panel={20804,60300,Sync::Online,{}};
    panel.weather.feed=Feed::Forecast;panel.weather.temp=6;panel.weather.humidity=74;
    panel.weather.wind10=3;panel.weather.icon=0;panel.weather.dir=2;
    panel.weather.daylight=1;panel.weather.issued=1005;panel.weather.connected=true;
    panel.battery=12;
    check(panel,"panel-battery.ppm");
    for(int level:{-1,0,1,20,21,73,100,101}){
        panel.battery=level;
        for(bool external:{false,true}){
            panel.external=external;
            assert(!captions.matches(panel));
            check(panel);
            check(panel,nullptr,129);
            Image layer(count,0);
            Canvas meter{layer.data(),0,Width,255};
            batteryLabel(meter,panel);
            for(int i=0;i<count;i++)if(layer[i]){
                assert(i%Width>=255&&i%Width<382&&i/Width>=42&&i/Width<65);
            }
            bool valid=level>=0&&level<=100;
            assert((std::count(layer.begin(),layer.end(),gold)>0)==external);
            assert((std::count(layer.begin(),layer.end(),lowPower)>0)==(valid&&level<=20));
            assert((layer[53*Width+348]!=0)==(valid&&level>0));
            assert((layer[53*Width+373]!=0)==(level==100));
        }
    }
    std::puts("Battery: unknown, zero, low, normal and full with/without external power, cached and direct, 32 checks passed.");
    std::puts("Panel: glyphs, bounded text, 21 cases plus fade, day, minute and weather changes; 20-column guards, clock timeout passed.");
    std::printf("Exact full/strip output. Peak sparse glyph reads %d B/frame, busiest strip %d/%d commands.\n",int(maxCommands*sizeof(unsigned)),peakStrip,maxDots);
}
