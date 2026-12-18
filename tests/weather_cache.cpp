// Host-only checks. Link ESP-IDF cJSON.c in C mode.
// weather_cache.exe [hangzhou.json [unix-time-for-offline-replay]]
#include "weather_body.h"
#include "weather_cache.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <initializer_list>

using namespace snow;
namespace {
constexpr long long epoch=1797497100; // 2026-12-17 16:45 in UTC+8
constexpr char fixture[]=R"({"latitude":30.264,"longitude":120.141,
"current_units":{"time":"unixtime","temperature_2m":"\u00b0C","relative_humidity_2m":"%",
"weather_code":"wmo code","wind_speed_10m":"m/s","wind_direction_10m":"\u00b0","is_day":""},
"current":{"time":1797497100,"temperature_2m":6.3,"relative_humidity_2m":74,"weather_code":0,
"wind_speed_10m":0.25,"wind_direction_10m":79,"is_day":1}})";

void bodyTests(){
    auto accept=[](const char* s,int depth){
        auto parsed=parseWeatherBody(s,int(strlen(s)),depth);
        assert(cJSON_IsObject(parsed));
        cJSON_Delete(parsed);
    };
    accept("{}",1);
    accept(R"({"esc":"{}[[[[[[\"}]\\","value":[false]})",2);
    accept("{\"list\":[{\"v\":42}]}\r\n",3);
    for(auto bad:{"","{","[]","null","{}{}","{}garbage",R"({"v":[1,]})",
                  R"({"missing":})",R"({"string":"unfinished})",R"({"v":{]})",
                  R"({"v":[{}]})",R"({"v":{"x":{}}})"}){
        assert(!parseWeatherBody(bad,int(strlen(bad)),2));
    }
    assert(!parseWeatherBody(nullptr,2,2));
    assert(!parseWeatherBody("{}",-1,2));
    assert(!parseWeatherBody("{}",2,0));
    assert(!parseWeatherBody("{}\0{}",5,2));
    assert(!parseWeatherBody("{}a",2,2)); // length must point to the terminator
    puts("PASS JSON framing, escapes, nested objects/arrays, depth, truncation and embedded NUL");
}

void reject(const char* input,int length,long long now=epoch){
    Weather w;
    w.temp=-9;
    w.meteo=false;
    w.feed=Feed::Forecast;
    strcpy(w.city,"Shanghai");
    unsigned char before[sizeof w];
    memcpy(before,&w,sizeof w);
    long long valid=123;
    assert(!hangzhouSnapshot(input,length,now,w,valid));
    assert(valid==123&&memcmp(before,&w,sizeof w)==0);
}
void snapshotTests(){
    constexpr int len=sizeof(fixture)-1;
    Weather w;
    strcpy(w.city,"Chengdu");
    long long valid=-1;
    assert(hangzhouSnapshot(fixture,len,epoch,w,valid));
    assert(valid==epoch&&w.feed==Feed::Cached&&w.meteo&&w.fallback&&!w.connected&&!w.city[0]);
    assert(w.issued==16*60+45&&w.temp==6&&w.humidity==74&&w.wind10==3&&w.dir==2);
    assert(w.icon==0&&w.daylight==1);
    assert(hangzhouSnapshot(fixture,len,epoch+3600,w,valid));
    assert(hangzhouSnapshot(fixture,len,epoch-300,w,valid));
    reject(fixture,len,epoch+3601);
    reject(fixture,len,epoch-301);
    reject(fixture,len,0);
    reject(nullptr,2);
    reject("{bad}",5);
    reject(fixture,len-1);

    // Test the 768-byte serial body budget before a single NUL terminator.
    char payload[770];
    memcpy(payload,fixture,len);
    memset(payload+len,' ',768-len);
    payload[768]=0;
    assert(hangzhouSnapshot(payload,768,epoch,w,valid));
    payload[768]=' ';
    payload[769]=0;
    reject(payload,769);
    payload[2]=0;
    reject(payload,768);
    auto change=[](const char* marker,const char* value){
        char buf[769];
        auto pos=strstr(fixture,marker);
        assert(pos);
        int n=snprintf(buf,sizeof buf,"%.*s%s%s",int(pos-fixture),fixture,value,pos+strlen(marker));
        assert(n>0&&n<769);
        reject(buf,n);
    };
    change("30.264","31.2304");
    change("120.141","121.4737");
    change("latitude","Latitude");
    change("longitude","lng");
    change("120.141","null");
    change("30.264","\"30.264\"");
    change("m/s","km/h");
    change("6.3","null");
    change("\"current\":","\"error\":true,\"current\":");
    change("\"current\":","\"other\":[[0]],\"current\":");
    change("\"current\":","\"current\" ");
    puts("PASS Hangzhou USB bounds, coordinates, clock validity, bad response rejection and unchanged previous data");
}
void cacheTests(){
    WeatherCache cache;
    constexpr long long tick=123;
    auto read=[&](long long elapsed,long long age,bool online=true){
        return cache.read(tick+elapsed,epoch+age,online);
    };
    assert(read(0,0).feed==Feed::Missing);
    Weather w;
    long long valid=0;
    assert(hangzhouSnapshot(fixture,sizeof(fixture)-1,epoch,w,valid));
    cache.put(w,valid,tick);
    assert(read(0,0).feed==Feed::Cached&&read(0,0).connected);
    assert(read(10,10,false).feed==Feed::Cached&&!read(10,10,false).connected);
    assert(read(11,11).feed==Feed::Cached); // a connection alone cannot refresh a USB sample
    assert(read(10799,10799).feed==Feed::Cached);
    assert(read(10800,20).feed==Feed::Missing);
    assert(read(20,10800).feed==Feed::Missing);
    assert(read(0,-301).feed==Feed::Missing);
    assert(read(0,-300).feed==Feed::Cached);
    assert(read(-1,0).feed==Feed::Missing);

    // A successful online update can replace the temporary USB entry.
    w.feed=Feed::Forecast;
    w.fallback=false;
    strcpy(w.city,"Ningbo");
    cache.put(w,epoch,tick);
    assert(read(0,0).feed==Feed::Forecast&&read(0,0).connected);
    assert(!read(0,0).fallback&&!strcmp(read(0,0).city,"Ningbo"));
    assert(read(1799,3599).feed==Feed::Forecast);
    assert(read(1800,1800).feed==Feed::Cached);
    assert(read(1,3600).feed==Feed::Cached);
    assert(read(2,2,false).feed==Feed::Cached);
    const auto revision=cache.revision;
    cache.miss();
    assert(cache.failed&&cache.revision!=revision);
    assert(read(3,3).feed==Feed::Cached&&read(3,3).temp==w.temp);
    assert(read(10800,10800).feed==Feed::Missing);
    cache.put(w,epoch+10801,tick+10801);
    assert(!cache.failed&&read(10801,10801).feed==Feed::Forecast);

    // Windy forecast timestamps may be ahead of the clock.
    w.meteo=false;
    cache.put(w,epoch+3600,tick);
    assert(read(0,0).feed==Feed::Forecast&&!read(0,0).meteo);
    assert(read(1800,1800).feed==Feed::Cached);
    assert(read(10800,10800).feed==Feed::Missing);
    puts("PASS USB stays cached, online replacement, 30-minute ageing, missed refresh, time correction and 3-hour expiry");
}
bool replay(const char* name,long long now){
    FILE* f=fopen(name,"rb");
    if(!f)return false;
    char buf[769];
    auto n=fread(buf,1,sizeof buf,f);
    bool ok=feof(f)&&!ferror(f)&&n<sizeof buf;
    fclose(f);
    if(!ok)return false;
    buf[n]=0;
    Weather w;long long valid=0;
    if(!hangzhouSnapshot(buf,int(n),now,w,valid))return false;
    WeatherCache cache;
    cache.put(w,valid,0);
    const Weather shown=cache.read(1,now+1,false);
    if(shown.feed!=Feed::Cached||!shown.fallback||!shown.meteo||shown.connected)return false;
    printf("PASS Hangzhou sample %d bytes valid=%lld CST %02d:%02d cached, temperature %d C, humidity %d%%\n",
        int(n),valid,shown.issued/60,shown.issued%60,shown.temp,shown.humidity);
    return true;
}
}
int main(int argc,char** argv){
    bodyTests();
    snapshotTests();
    cacheTests();
    if(argc>1&&!replay(argv[1],argc>2?strtoll(argv[2],nullptr,10):time(nullptr))){
        fputs("Hangzhou replay invalid, out of date or unreadable\n",stderr);
        return 1;
    }
    return 0;
}
