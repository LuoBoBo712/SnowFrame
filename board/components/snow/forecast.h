#pragma once
#include "panel.h"
#include "solar.h"
namespace snow {
// Input in degrees C, %, m/s, and the Windy ptype code. Missing series use -999.
inline bool forecast(Weather& out, float temp,float humidity,float u,float v,int type,float clouds,int minute,bool trial){
    if(!(temp>=-100 && temp<=65) || minute<0 || minute>=1440)return false;
    out.temp=int(temp+(temp<0?-.5f:.5f));
    out.humidity=humidity>=0&&humidity<=100?int(humidity+.5f):-1;
    if(u>=-150&&u<=150&&v>=-150&&v<=150){
        out.wind10=int(10*__builtin_sqrtf(u*u+v*v)+.5f);
        out.dir=out.wind10>0?(int((fatan2(-u,-v)/rad+382.5)/45)&7):0;
    }else{out.wind10=-1;out.dir=0;}
    out.icon=type==5?4:type==7?5:(type==1||type==3)?3:
             clouds<0?7:clouds>=80?2:clouds>=25?1:0;
    out.feed=trial?Feed::Trial:Feed::Forecast;
    out.issued=minute;
    return true;
}
}
