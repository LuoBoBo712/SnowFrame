// Desktop-only parser checks. Link the ESP-IDF cJSON.c as a C object.
// meteo.exe [open-meteo-response.json [unix-time-for-offline-replay]]
#include "meteo.h"
#include <assert.h>
#include <initializer_list>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

using namespace snow;
namespace {
constexpr long long stamp=1797497100; // 16:45 Beijing time
constexpr char good[]=R"({
  "current_units":{"time":"unixtime","temperature_2m":"\u00b0C",
    "relative_humidity_2m":"%","weather_code":"wmo code","wind_speed_10m":"m/s",
    "wind_direction_10m":"\u00b0","is_day":""},
  "current":{"time":1797497100,"temperature_2m":-2.5,"relative_humidity_2m":43.5,
    "weather_code":71,"wind_speed_10m":0.25,"wind_direction_10m":79,"is_day":1}
})";

void rejected(const cJSON* j,long long now=stamp){
    Weather w;
    w.feed=Feed::Cached;
    w.meteo=false;
    w.temp=31;
    w.connected=true;
    strcpy(w.city,"Fuzhou");
    unsigned char before[sizeof w];
    memcpy(before,&w,sizeof w);
    assert(!meteoJson(j,now,w));
    assert(memcmp(before,&w,sizeof w)==0);
}
void invalidField(const char* name,const char* value,bool unit=false){
    auto j=cJSON_Parse(good);
    auto obj=cJSON_GetObjectItem(j,unit?"current_units":"current");
    if(value){
        auto replacement=cJSON_Parse(value);
        assert(replacement&&cJSON_ReplaceItemInObject(obj,name,replacement));
    }else cJSON_DeleteItemFromObject(obj,name);
    rejected(j);
    cJSON_Delete(j);
}
void invalidResponses(){
    rejected(nullptr);
    for(auto body:{"[]","{}","{\"error\":true}","{\"current\":null}","{\"current_units\":{}}"}){
        auto j=cJSON_Parse(body);
        rejected(j);cJSON_Delete(j);
    }
    auto j=cJSON_Parse(good);
    rejected(j,0);
    rejected(j,stamp-301);
    rejected(j,stamp+3601);
    cJSON_AddTrueToObject(j,"error");
    rejected(j);cJSON_Delete(j);
    for(auto name:{"time","temperature_2m","relative_humidity_2m","weather_code",
                   "wind_speed_10m","wind_direction_10m","is_day"}){
        invalidField(name,nullptr);
        invalidField(name,"null");
        invalidField(name,R"("1")");
        invalidField(name,nullptr,true);
        invalidField(name,R"("wrong")",true);
    }
    invalidField("temperature_2m",R"("°F")",true);
    invalidField("wind_speed_10m",R"("km/h")",true);
    invalidField("time","1797497100000");
    invalidField("time","1797497100.5");
    invalidField("temperature_2m","65.1");
    invalidField("temperature_2m","-101");
    invalidField("relative_humidity_2m","-0.1");
    invalidField("relative_humidity_2m","100.1");
    invalidField("weather_code","2.6");
    invalidField("weather_code","42");
    invalidField("weather_code","1e300");
    invalidField("wind_direction_10m","-1");
    invalidField("wind_direction_10m","361");
    invalidField("wind_speed_10m","-0.1");
    invalidField("wind_speed_10m","151");
    invalidField("is_day","0.1");
    invalidField("is_day","2");
}
void validResponses(){
    auto j=cJSON_Parse(good);
    auto data=cJSON_GetObjectItem(j,"current");
    auto set=[&](const char* key,double value){
        auto item=cJSON_GetObjectItem(data,key);
        assert(item);
        cJSON_SetNumberValue(item,value);
    };
    Weather w;
    w.feed=Feed::Cached;
    w.meteo=false;
    w.fallback=w.connected=true;
    strcpy(w.city,"Hangzhou");
    assert(meteoJson(j,stamp-300,w)&&meteoJson(j,stamp+3600,w));
    assert(w.feed==Feed::Forecast&&w.meteo&&w.fallback&&w.connected&&!strcmp(w.city,"Hangzhou"));
    assert(w.temp==-3&&w.humidity==44&&w.wind10==3&&w.dir==2&&w.issued==16*60+45);
    assert(w.daylight==1&&w.icon==4);

    const int map[][2]={{0,0},{1,0},{2,1},{3,2},{45,8},{48,8},{51,3},{53,3},{55,3},
        {56,11},{57,11},{61,3},{63,3},{65,3},{66,11},{67,11},{71,4},{73,4},{75,4},
        {77,4},{80,3},{81,3},{82,3},{85,4},{86,4},{95,9},{96,10},{97,9},{99,10}};
    for(const auto& e:map){
        set("weather_code",e[0]);
        assert(meteoJson(j,stamp,w)&&w.icon==e[1]);
    }
    for(int i=0;i<8;++i){
        set("wind_direction_10m",i*45+22.49);
        assert(meteoJson(j,stamp,w)&&w.dir==i);
        set("wind_direction_10m",i*45+22.5);
        assert(meteoJson(j,stamp,w)&&w.dir==((i+1)&7));
    }
    set("wind_direction_10m",360);
    set("temperature_2m",1.5);
    set("relative_humidity_2m",100);
    set("is_day",0);
    set("time",1797523200);
    assert(meteoJson(j,1797523200,w)&&w.issued==0&&w.temp==2&&w.humidity==100&&w.dir==0&&w.daylight==0);
    set("wind_direction_10m",135);
    set("wind_speed_10m",0);
    set("time",2208988800); // 2040-01-01 UTC
    assert(meteoJson(j,2208988800LL,w)&&w.issued==480&&w.dir==0&&w.wind10==0);
    cJSON_Delete(j);
}
bool sample(const char* name,long long now){
    FILE* f=fopen(name,"rb");
    if(!f)return false;
    char text[4096];
    auto n=fread(text,1,sizeof text,f);
    const bool complete=feof(f)&&!ferror(f);
    fclose(f);
    if(!complete||n==0||n==sizeof text||memchr(text,0,n))return false;
    text[n]=0;
    cJSON* j=cJSON_ParseWithOpts(text,nullptr,1);
    Weather w;
    bool ok=meteoJson(j,now,w);
    if(ok)printf("Open-Meteo sample %d bytes OK, CST %02d:%02d %d C %d%% wind10=%d dir=%d icon=%d day=%d\n",
        int(n),w.issued/60,w.issued%60,w.temp,w.humidity,w.wind10,w.dir,w.icon,w.daylight);
    cJSON_Delete(j);return ok;
}
}
int main(int argc,char** argv){
    invalidResponses();
    validResponses();
    puts("PASS Open-Meteo 29 WMO codes, 8 compass sectors, UTC+8 rollover, 2040, rounding, units, freshness and cache preservation");
    if(argc>1&&!sample(argv[1],argc>2?strtoll(argv[2],nullptr,10):time(nullptr))){
        fputs("Weather sample unreadable, out of date or invalid\n",stderr);return 1;
    }
    return 0;
}
