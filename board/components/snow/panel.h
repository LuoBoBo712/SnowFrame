#pragma once
#include "frame.h"
namespace snow {
enum class Feed:int { Demo, Forecast, Trial, Cached, Missing };
enum class Sync:int { Local, Online, Waiting, Hold };
struct Weather {
    Feed feed=Feed::Missing;
    int temp=0, humidity=-1, wind10=-1, dir=0, icon=7;
    int issued=-1; // local forecast validity minute
    bool meteo=true, connected=false, fallback=false;
    int daylight=-1; // 0 night, 1 day, -1 unknown
    char city[32]={}; // empty = Hangzhou, otherwise romanized automatic location
};
struct Panel {
    int day,second;Sync sync;Weather weather;
    int battery=-1; // Percent, -1 if absent or the gauge is unavailable.
    bool external=false; // Input power is present, even if not charging.
};
class Touch {
    bool active=false,moved=false,open=false;
    int x0=0,y0=0;
    unsigned down=0,changed=0;
public:
    static constexpr unsigned lifetime=12000;
    void toggle(unsigned ms){open=!(open && ms-changed<lifetime);changed=ms;}
    void cancel(){active=false;}
    void sample(bool pressed,int x,int y,unsigned ms){
        if(pressed&&!active){active=true;down=ms;x0=x;y0=y;moved=false;}
        if(pressed){
            const int dx=x-x0,dy=y-y0;
            if(dx*dx+dy*dy>(Width/40)*(Width/40))moved=true;
        }else if(active){
            active=false;
            if(!moved && ms-down<=450)toggle(ms);
        }
    }
    int alpha(unsigned ms)const{
        unsigned t=ms-changed;
        if(!open||t>=lifetime)return 0;
        return t<200?int(t*255/200):t>lifetime-360?int((lifetime-t)*255/360):255;
    }
};
// Renderer only. Call once before dispatching the two strip producers and
// after both producers have finished the previous frame. No input is retained
// by reference. paintPanel also works without this call via the direct path.
void preparePanel(const Panel& data);
void paintPanel(Pixel* pixels,int first,int width,const Panel& data,int alpha);
}
