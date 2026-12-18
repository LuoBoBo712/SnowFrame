#pragma once
#include "windy.h"

namespace snow {
// Open-Meteo current.weather_code (WMO WW) -> panel icon and description.
// https://open-meteo.com/en/docs#weather_variable_documentation
inline int meteoIcon(int code){
    switch(code){
    case 0: case 1:return 0;
    case 2:return 1;
    case 3:return 2;
    case 45: case 48:return 8;
    case 51: case 53: case 55: case 61: case 63: case 65:
    case 80: case 81: case 82:return 3;
    case 56: case 57: case 66: case 67:return 11;
    case 71: case 73: case 75: case 77: case 85: case 86:return 4;
    case 95: case 97:return 9;
    case 96: case 99:return 10;
    default:return -1;
    }
}

// The model reports a validity time on a 15-minute grid. Allow a small RTC
// error, but do not promote an old cached response to fresh conditions.
inline bool meteoJson(const cJSON* j,long long now,Weather& w){
    if(!cJSON_IsObject(j))return false;
    const auto error=get(j,"error"),data=get(j,"current"),units=get(j,"current_units");
    if((error&&!cJSON_IsFalse(error))||!cJSON_IsObject(data)||!cJSON_IsObject(units))return false;
    auto read=[&](const char* name,const char* unit,double low,double high,double& value){
        const auto v=get(data,name),u=get(units,name);
        if(!cJSON_IsNumber(v)||!cJSON_IsString(u)||strcmp(u->valuestring,unit)!=0)return false;
        value=v->valuedouble;
        return value>=low&&value<=high;
    };

    double time,temp,humidity,speed,angle,day,code;
    if(!read("time","unixtime",1577836800.,4102444799.,time)||
       !read("temperature_2m","°C",-100,65,temp)||
       !read("relative_humidity_2m","%",0,100,humidity)||
       !read("wind_speed_10m","m/s",0,150,speed)||
       !read("wind_direction_10m","°",0,360,angle)||
       !read("is_day","",0,1,day)||
       !read("weather_code","wmo code",0,99,code))return false;
    const auto valid=static_cast<long long>(time);
    if(time!=valid||now<valid-300||now>valid+3600||day!=int(day)||code!=int(code))return false;
    const int icon=meteoIcon(int(code));
    if(icon<0)return false;

    // Validate all fields first so failed updates leave the last good
    // forecast intact. Location and connection state belong to the caller.
    w.feed=Feed::Forecast;
    w.meteo=true;
    w.issued=int((valid/60+480)%1440);
    w.temp=int(temp+(temp<0?-.5:.5));
    w.humidity=int(humidity+.5);
    w.wind10=int(speed*10+.5);
    w.dir=w.wind10?(int((angle+22.5)/45)&7):0;
    w.daylight=int(day);
    w.icon=icon;
    return true;
}
}
