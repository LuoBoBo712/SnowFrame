#pragma once
#include "panel.h"
namespace snow {
// This state is kept in RAM. Measure age with the monotonic clock as well
// as UTC so an RTC correction cannot silently extend the life of old data.
struct WeatherCache {
    Weather data{};
    long long utc=-1, received=-1;
    bool failed=false;
    unsigned revision=0;
    void put(Weather w,long long valid,long long now){
        data=w;utc=valid;received=now;failed=false;++revision;
    }
    void miss(){failed=true;++revision;}
    Weather read(long long now,long long epoch,bool connected)const{
        Weather w=data;
        w.connected=connected;
        if(received<0 || now<received || now-received>=10800 ||
            (w.meteo && (epoch<utc-300 || epoch-utc>=10800))){
            w.feed=Feed::Missing;
        }else if(w.feed==Feed::Forecast &&
            (!connected || failed || now-received>=1800 || (w.meteo && epoch-utc>=3600))){
            w.feed=Feed::Cached;
        }
        return w;
    }
};
}
