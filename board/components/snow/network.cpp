#include "network.h"
#ifdef ESP_PLATFORM
#include "weather_body.h"
#include "weather_cache.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_netif_sntp.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_timer.h"

namespace snow {
namespace {
portMUX_TYPE guard=portMUX_INITIALIZER_UNLOCKED;
WeatherCache cache;
bool station=false,paused=false,requestActive=false;
TaskHandle_t weatherTask=nullptr;
unsigned networkId=0;
constexpr char tag[]="gongga";
long long lastSync=-1;
bool started=false,autoLocate=true;
char pointKey[193]={};
long long uptime(){return esp_timer_get_time()/1000000;}
void synced(struct timeval*){
    auto at=uptime();
    portENTER_CRITICAL(&guard);lastSync=at;portEXIT_CRITICAL(&guard);
    ESP_LOGI(tag,"SNTP synchronized");
}
struct Body{char *bytes;int used,cap;bool failed;};
esp_err_t receive(esp_http_client_event_t* ev){
    if(ev->event_id!=HTTP_EVENT_ON_DATA)return ESP_OK;
    auto &b=*static_cast<Body*>(ev->user_data);
    if(ev->data_len<0||ev->data_len>=b.cap-b.used){b.failed=true;return ESP_FAIL;}
    memcpy(b.bytes+b.used,ev->data,ev->data_len);b.used+=ev->data_len;
    return ESP_OK;
}
cJSON* fetch(const char* url,const char* post=nullptr){
    Body b{nullptr,0,post?49152:3072,false};
    b.bytes=static_cast<char*>(malloc(b.cap));
    if(!b.bytes)return nullptr;
    esp_http_client_config_t config{};
    config.user_agent="GonggaFrame/0.23";
    config.url=url;config.event_handler=receive;config.user_data=&b;
    config.crt_bundle_attach=esp_crt_bundle_attach;config.timeout_ms=7000;
    config.disable_auto_redirect=true;
    auto client=esp_http_client_init(&config);
    cJSON* result=nullptr;
    if(client){
        bool ready=!post || (esp_http_client_set_method(client,HTTP_METHOD_POST)==ESP_OK &&
            esp_http_client_set_header(client,"Content-Type","application/json")==ESP_OK &&
            esp_http_client_set_post_field(client,post,strlen(post))==ESP_OK);
        if(ready && esp_http_client_perform(client)==ESP_OK &&
           esp_http_client_get_status_code(client)==200 && !b.failed &&
           esp_http_client_is_complete_data_received(client)){
            b.bytes[b.used]=0;
            result=parseWeatherBody(b.bytes,b.used,6);
        }
        esp_http_client_cleanup(client);
    }
    free(b.bytes);return result;
}
bool updateWindy(const Place& p,Weather& out){
    auto j=cJSON_CreateObject();
    if(!j)return false;
    const char* params[]={"temp","wind","rh","ptype","lclouds","mclouds","hclouds"};
    bool ok=cJSON_AddNumberToObject(j,"lat",p.lat)&&cJSON_AddNumberToObject(j,"lon",p.lon)&&
        cJSON_AddStringToObject(j,"model","gfs")&&cJSON_AddStringToObject(j,"key",pointKey);
    auto ps=cJSON_AddArrayToObject(j,"parameters"),levels=cJSON_AddArrayToObject(j,"levels");
    ok=ok&&ps&&levels&&cJSON_AddItemToArray(levels,cJSON_CreateString("surface"));
    for(auto name:params)ok=ok&&cJSON_AddItemToArray(ps,cJSON_CreateString(name));
    char* body=ok?cJSON_PrintUnformatted(j):nullptr;
    cJSON_Delete(j);
    if(!body)return false;
    auto result=fetch("https://api.windy.com/api/point-forecast/v2",body);
    cJSON_free(body);
    bool good=result&&windyJson(result,time(nullptr),out);
    cJSON_Delete(result);return good;
}
bool updateMeteo(const Place& p,Weather& out,long long& valid){
    char url[320];
    const int n=snprintf(url,sizeof url,
        "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
        "&current=temperature_2m,relative_humidity_2m,weather_code,wind_speed_10m,wind_direction_10m,is_day"
        "&wind_speed_unit=ms&timeformat=unixtime",p.lat,p.lon);
    if(n<1||n>=int(sizeof url))return false;
    auto j=fetch(url);
    const bool ok=j && meteoJson(j,time(nullptr),out);
    if(ok)valid=static_cast<long long>(get(get(j,"current"),"time")->valuedouble);
    cJSON_Delete(j);
    return ok;
}
bool link(unsigned &id){
    portENTER_CRITICAL(&guard);
    id=networkId;bool up=station&&!paused;
    portEXIT_CRITICAL(&guard);
    return up;
}
// Only one worker owns HTTP. Acquire under the same lock as pauseServices()
// so a request cannot start between the idle test and esp_wifi_stop().
struct WeatherCycle {
    bool active;
    explicit WeatherCycle(unsigned &id){
        portENTER_CRITICAL(&guard);
        id=networkId;
        active=station&&!paused;
        if(active)requestActive=true;
        portEXIT_CRITICAL(&guard);
    }
    ~WeatherCycle(){
        if(!active)return;
        portENTER_CRITICAL(&guard);
        requestActive=false;
        portEXIT_CRITICAL(&guard);
    }
};
void worker(void*){
    Place p;
    unsigned previous=0;
    long long nextLocation=0,nextWeather=0;
    bool detected=false;
    int backoff=30;
    for(;;){
        unsigned id;
        ulTaskNotifyTake(pdTRUE,link(id)?pdMS_TO_TICKS(1000):portMAX_DELAY);
        WeatherCycle cycle(id);
        if(!cycle.active||time(nullptr)<1735689600LL)continue;
        const auto now=uptime();
        if(id!=previous){
            p=Place{};detected=false;previous=id;
            nextLocation=nextWeather=0;
            backoff=30;
        }
        if(autoLocate && now>=nextLocation){
            auto j=fetch("https://ipwho.is/?fields=success,city,latitude,longitude");
            Place candidate;
            bool found=j&&locationJson(j,candidate);
            cJSON_Delete(j);
            if(found){
                if(!detected || p.lat!=candidate.lat || p.lon!=candidate.lon ||
                    strcmp(p.city,candidate.city)!=0)nextWeather=0;
                p=candidate;detected=true;
            }
            nextLocation=now+(found?21600:1800);
        }
        unsigned current;
        if(now<nextWeather || !link(current) || current!=id)continue;
        Weather w{};
        strcpy(w.city,p.city);
        w.fallback=!detected;
        long long valid=time(nullptr);
        bool ok=false;
        if(*pointKey){
            w.meteo=false;
            ok=updateWindy(p,w);
        }
        if(!ok){
            if(!link(current)||current!=id)continue;
            ok=updateMeteo(p,w,valid);
        }
        const auto end=uptime();
        portENTER_CRITICAL(&guard);
        const bool same=station&&id==networkId;
        if(same){
            if(ok)cache.put(w,valid,end);
            else cache.miss();
        }
        portEXIT_CRITICAL(&guard);
        if(!same)continue;
        nextWeather=end+(ok?(w.meteo?900:1800):backoff);
        backoff=ok?30:backoff<150?backoff*2:300;
        ESP_LOGI(tag,"weather fetch=%d provider=%s default_city=%d stack_min=%u",ok,
            w.meteo?"Open-Meteo":"Windy",w.fallback,unsigned(uxTaskGetStackHighWaterMark(nullptr)));
    }
}
}
bool pauseServices(){
    portENTER_CRITICAL(&guard);
    paused=true;
    const bool idle=!requestActive;
    portEXIT_CRITICAL(&guard);
    return idle;
}
void stationReady(bool online){
    portENTER_CRITICAL(&guard);
    paused=false;
    if(station!=online){
        station=online;
        ++networkId;
        if(!online)cache.miss();
    }
    portEXIT_CRITICAL(&guard);
    if(online&&weatherTask)xTaskNotifyGive(weatherTask);
}
bool cacheHangzhou(const char* json,int size){
    long long valid=0;
    Weather w{};
    if(!hangzhouSnapshot(json,size,time(nullptr),w,valid))return false;
    auto at=uptime();
    portENTER_CRITICAL(&guard);
    bool accept=(!station||paused) && (cache.received<0 || valid>=cache.utc);
    if(accept)cache.put(w,valid,at);
    portEXIT_CRITICAL(&guard);
    return accept;
}
Snapshot services(){
    portENTER_CRITICAL(&guard);
    auto data=cache;auto when=lastSync;
    const bool online=station&&!paused;
    portEXIT_CRITICAL(&guard);
    const auto now=uptime();
    auto w=data.read(now,time(nullptr),online);
    const auto sync=when<0?Sync::Waiting:!online||now-when>7200?Sync::Hold:Sync::Online;
    return {w,sync,data.revision};
}
esp_err_t startServices(const char* key,bool locate){
    if(started)return ESP_ERR_INVALID_STATE;
    if(key&&strlen(key)>=sizeof(pointKey))return ESP_ERR_INVALID_ARG;
    esp_sntp_config_t cfg=ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.aliyun.com");
    cfg.sync_cb=synced;
#if CONFIG_LWIP_SNTP_MAX_SERVERS >= 2
    cfg.servers[1]="ntp.tencent.com";
    cfg.num_of_servers=2;
#endif
    auto rc=esp_netif_sntp_init(&cfg);
    if(rc!=ESP_OK)return rc;
    started=true;
    autoLocate=locate;
    if(key)strcpy(pointKey,key);
    // TLS buffers live in PSRAM via sdkconfig. Keep the task stack internal.
    if(xTaskCreatePinnedToCore(worker,"gongga_weather",10240,nullptr,2,&weatherTask,0)!=pdPASS){
        esp_netif_sntp_deinit();started=false;
        ESP_LOGW(tag,"Weather task not started");
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(tag,"Clock and weather ready; automatic location=%d",locate);
    return ESP_OK;
}
}
#endif
