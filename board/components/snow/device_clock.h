#pragma once
#include "clock.h"
#include "frame.h"
#include "panel.h"
#ifdef ESP_PLATFORM
#include <time.h>
#include "esp_timer.h"
namespace snow {
// The board's RTC or network time service must set system time in UTC.
inline ClockReading deviceClock(int utcOffsetMinutes=480){
    return clockAt(time(nullptr),esp_timer_get_time()/1000000ULL,utcOffsetMinutes);
}
// send(x, width, height, data) must consume/copy data before returning.
// scratch must hold at least Height * 32 pixels. One clock sample per frame.
template<class Send>
inline bool drawDeviceFrame(Pixel *scratch,View view,float wind,bool fog,Send send,
                            int offsetMinutes=480,const Touch* touch=nullptr,
                            Weather weather={}, Sync sync=Sync::Waiting){
    const auto now=deviceClock(offsetMinutes);
    int alpha=touch?touch->alpha(unsigned(esp_timer_get_time()/1000)):0;
    const Panel panel{now.day,now.second,now.synchronized?sync:Sync::Waiting,weather};
    for(int x=0;x<Width;x+=32){
        if(!renderColumns(scratch,x,32,view,wind,fog,now.second,now.day))return false;
        if(alpha)paintPanel(scratch,x,32,panel,alpha);
        if(!send(x,32,Height,scratch))return false;
    }
    return true;
}
}
#endif
