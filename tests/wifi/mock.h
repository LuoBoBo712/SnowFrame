#pragma once
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cstdlib>
#include "station_memory.h"

// Fakes are process-local. No socket can be created and no NVS file exists.
namespace sim {
using provision::portal::Profile;
using provision::station::Book;
Book flash{},staged{};
Profile old{},older{};
bool legacy=false,separate=false,denyWrite=false,denyCommit=false,dropAtCommit=false;
size_t length=0;
unsigned sets=0,commits=0,connects=0;
unsigned stops=0,syncStops=0,syncStarts=0,notifications=0;
int stopResult=0;
bool paused=false,requestActive=false;
void (*onWait)(int)=nullptr;
int result=0;
bool linked=false;
bool address=false;
char target[33]{},joined[33]{};
void drop();
}
using nvs_handle_t=int;
using esp_err_t=int;
enum {ESP_ERR_WIFI_NOT_STARTED=-2,MALLOC_CAP_SPIRAM=1,MALLOC_CAP_8BIT=2};
void* heap_caps_calloc(size_t n,size_t bytes,int caps){
    assert(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    return std::calloc(n,bytes);
}
void heap_caps_free(void* p){std::free(p);}
enum {ESP_OK=0,ESP_ERR_NVS_NOT_FOUND=-1,NVS_READWRITE=1,NVS_READONLY=2};
int nvs_open(const char*,int,nvs_handle_t*){return ESP_OK;}
void nvs_close(int){}
int nvs_get_u8(int,const char*,uint8_t*){return -1;}
int nvs_get_blob(int,const char* k,void* dest,size_t* n){
    using namespace sim;
    if(!strcmp(k,"station_v2")&&length&&length<=*n){
        memcpy(dest,&flash,length);*n=length;return 0;
    }
    if(!strcmp(k,"station_v1")&&legacy&&*n==sizeof old){
        memcpy(dest,&old,sizeof old);return 0;
    }
    return ESP_ERR_NVS_NOT_FOUND;
}
int nvs_get_str(int,const char* k,char* dest,size_t* n){
    using namespace sim;
    if(!separate)return ESP_ERR_NVS_NOT_FOUND;
    const char* v=!strcmp(k,"ssid")?older.name:!strcmp(k,"pass")?older.password:nullptr;
    if(!v||!*v||strlen(v)+1>*n)return ESP_ERR_NVS_NOT_FOUND;
    strcpy(dest,v);*n=strlen(v)+1;return 0;
}
int nvs_set_blob(int,const char* k,const void* src,size_t n){
    using namespace sim;
    assert(!strcmp(k,"station_v2")&&n==sizeof staged);
    ++sets;
    if(denyWrite)return -1;
    memcpy(&staged,src,n);return 0;
}
int nvs_commit(int){
    using namespace sim;
    ++commits;
    if(denyCommit)return -1;
    assert(staged.valid());
    flash=staged;length=sizeof flash;
    if(dropAtCommit)drop();
    return 0;
}

using esp_event_base_t=int;
struct esp_netif_t{} simStation,simAP;
struct esp_netif_ip_info_t{struct { uint32_t addr; } ip;};
struct ip_event_got_ip_t{esp_netif_t* esp_netif;esp_netif_ip_info_t ip_info;};
struct wifi_init_config_t{int nvs_enable;};
struct wifi_config_t{
    struct {
        uint8_t ssid[32],password[64];
        struct { int authmode; } threshold;
        struct { bool capable; } pmf_cfg;
        int ssid_len,authmode,max_connection,channel;
    } sta,ap;
};
struct wifi_ap_record_t{unsigned char ssid[33];};
enum {ESP_EVENT_ANY_ID=1,WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,WIFI_EVENT_STA_STOP,
      IP_EVENT,IP_EVENT_STA_LOST_IP,IP_EVENT_STA_GOT_IP,WIFI_STORAGE_RAM,WIFI_IF_STA,
      WIFI_AUTH_OPEN,WIFI_AUTH_WPA2_PSK,WIFI_PS_MIN_MODEM,WIFI_MODE_STA,WIFI_MODE_APSTA,
      WIFI_IF_AP,ESP_LOG_NONE};
#define WIFI_INIT_CONFIG_DEFAULT() {}
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
void esp_log_level_set(const char*,int){}
int esp_netif_init(){return 0;}
int esp_event_loop_create_default(){return 0;}
esp_netif_t* esp_netif_create_default_wifi_sta(){return &simStation;}
esp_netif_t* esp_netif_create_default_wifi_ap(){return &simAP;}
int esp_wifi_init(wifi_init_config_t*){return 0;}
int esp_wifi_set_storage(int){return 0;}
int esp_event_handler_register(int,int,void(*)(void*,int,int32_t,void*),void*){return 0;}
int esp_wifi_set_config(int mode,wifi_config_t* cfg){
    if(mode==WIFI_IF_STA)memcpy(sim::target,cfg->sta.ssid,32);return 0;
}
int esp_wifi_start(){return 0;}
void esp_wifi_set_ps(int){}
int esp_wifi_stop(){
    ++sim::stops;
    if(!sim::stopResult)sim::linked=sim::address=false;
    return sim::stopResult;
}
int esp_wifi_set_mode(int){return 0;}
int esp_wifi_connect(){++sim::connects;return sim::result;}
int esp_wifi_disconnect(){sim::linked=false;sim::address=false;return 0;}
int esp_wifi_sta_get_ap_info(wifi_ap_record_t* r){
    memcpy(r->ssid,sim::joined,33);return sim::linked?0:-1;
}
int esp_netif_get_netif_impl_name(esp_netif_t*,char*){return -1;}
bool esp_netif_is_netif_up(esp_netif_t*){return false;}
int esp_netif_get_ip_info(esp_netif_t*,esp_netif_ip_info_t* ip){
    ip->ip.addr=sim::address?1:0;return 0;
}
int esp_netif_sntp_start(){++sim::syncStarts;return 0;}
void esp_sntp_stop(){++sim::syncStops;}
uint32_t esp_random(){return 1;}
int64_t esp_timer_get_time(){return 1;}

struct ifreq {char ifr_name[18];};
struct sockaddr_in {int sin_family,sin_port;struct {uint32_t s_addr;}sin_addr;};
struct sockaddr{};
using socklen_t=unsigned;
enum {AF_INET=1,SOCK_STREAM,IPPROTO_TCP,SOL_SOCKET,SO_REUSEADDR,SO_BINDTODEVICE,F_SETFL,O_NONBLOCK};
int socket(int,int,int){assert(false);return -1;}
int fcntl(int,int,int){return -1;}
int setsockopt(int,int,int,const void*,int){return -1;}
int bind(int,sockaddr*,int){return -1;}
int accept(int,sockaddr*,socklen_t*){return -1;}
int listen(int,int){return -1;}
int send(int,const char*,size_t,int){return -1;}
int recv(int,char*,size_t,int){return -1;}
int close(int){return -1;}
unsigned htonl(unsigned v){return v;}
unsigned htons(unsigned v){return v;}
unsigned ntohl(unsigned v){return v;}

using portMUX_TYPE=int;
enum {portMUX_INITIALIZER_UNLOCKED=0,pdPASS=1,pdTRUE=1,portMAX_DELAY=-1};
using TaskHandle_t=void*;
void portENTER_CRITICAL(int*){}
void portEXIT_CRITICAL(int*){}
int pdMS_TO_TICKS(int x){return x;}
void vTaskDelay(int){}
int xTaskCreatePinnedToCore(void(*)(void*),const char*,int,void*,int,TaskHandle_t* out,int){
    *out=&simStation;
    return pdPASS;
}
void xTaskNotifyGive(TaskHandle_t owner){assert(owner==&simStation);++sim::notifications;}
void ulTaskNotifyTake(int clear,int ticks){
    assert(clear==pdTRUE&&sim::onWait);
    sim::onWait(ticks);
}
namespace snow {
enum class Sync {Online};
struct State{Sync sync;};
bool pauseServices(){sim::paused=true;return !sim::requestActive;}
void stationReady(bool){sim::paused=false;}
int startServices(const char*,bool){return 0;}
State services(){return {};}
}
