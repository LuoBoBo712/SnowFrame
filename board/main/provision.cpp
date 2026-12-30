#include "provision.h"
#include "esp_heap_caps.h"
#include "station_memory.h"
#include "network.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "nvs.h"
#include "lwip/sockets.h"
#include <atomic>
#include <stdio.h>
#include <fcntl.h>
#include <errno.h>

namespace provision {
namespace {
using portal::Profile;
constexpr char tag[]="setup";
constexpr char apName[]="Gongga-Setup";
constexpr char slot[]="station_v2";
constexpr uint32_t apAddress=0xc0a80401u;
constexpr int64_t second=1000000LL;
portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
Status view{};
enum class Link {Down, Associating, Assigned, Verified};
std::atomic<Link> stationLink{Link::Down};
bool online(){return stationLink.load()==Link::Verified;}
void confirmLink(){
    // A disconnect during a flash commit must win over the earlier IP event.
    Link assigned=Link::Assigned;
    stationLink.compare_exchange_strong(assigned,Link::Verified);
}
std::atomic<unsigned> clicks{0};
enum class Power { Awake, Requested, Parked };
std::atomic<Power> power{Power::Awake};
TaskHandle_t owner=nullptr;
esp_netif_t *sta=nullptr,*ap=nullptr;
bool initialized=false,on=false,servicesStarted=false;
bool autoIp=true;
station::Book saved{};
station::Retry retry{};
Profile candidate{};
char key[193]{};
int listener=-1;
int64_t expiry=0,tryAt=0,tryUntil=0,closeAt=0,serviceAt=0;
enum class Phase {Idle,Pending,Checking,Failed,Stored,StorageError};
Phase phase=Phase::Idle;
const char* phaseText(){
    switch(phase){
    case Phase::Pending:case Phase::Checking:return "checking";
    case Phase::Failed:return "failed";
    case Phase::Stored:return "ok";
    case Phase::StorageError:return "storage";
    default:return "idle";
    }
}
void readSaved(){
    nvs_handle_t h;
    if(nvs_open("snow",NVS_READONLY,&h)!=ESP_OK)return;
    size_t n=sizeof saved;
    if(nvs_get_blob(h,slot,&saved,&n)!=ESP_OK || n!=sizeof saved || !saved.valid()){
        // Leave the old keys intact for rollback. A legacy single profile
        // participates immediately, even before the first list update.
        saved={};
        auto& old=saved.entries[0];
        n=sizeof old;
        if(nvs_get_blob(h,"station_v1",&old,&n)==ESP_OK &&
           n==sizeof old && portal::valid(old)){
            saved.count=1;
        }else{
            old={};
            n=sizeof old.name;
            bool have=nvs_get_str(h,"ssid",old.name,&n)==ESP_OK;
            n=sizeof old.password;
            auto r=nvs_get_str(h,"pass",old.password,&n);
            if(have&&(r==ESP_OK||r==ESP_ERR_NVS_NOT_FOUND)&&portal::valid(old))
                saved.count=1;
            else old={};
        }
    }
    n=sizeof key;
    if(nvs_get_str(h,"windy",key,&n)!=ESP_OK)key[0]=0;
    uint8_t v=1;
    nvs_get_u8(h,"auto_ip",&v);autoIp=v!=0;
    nvs_close(h);
}
bool storeBook(const station::Book& next){
    nvs_handle_t h;
    if(nvs_open("snow",NVS_READWRITE,&h)!=ESP_OK)return false;
    bool ok=nvs_set_blob(h,slot,&next,sizeof next)==ESP_OK && nvs_commit(h)==ESP_OK;
    nvs_close(h);
    return ok;
}
void clearLink(){
    stationLink.store(Link::Down);
}
void event(void*,esp_event_base_t base,int32_t id,void* payload){
    if((base==WIFI_EVENT && (id==WIFI_EVENT_STA_DISCONNECTED || id==WIFI_EVENT_STA_STOP)) ||
       (base==IP_EVENT && id==IP_EVENT_STA_LOST_IP)){
        clearLink();
    }
    if(base==IP_EVENT && id==IP_EVENT_STA_GOT_IP){
        auto* info=static_cast<ip_event_got_ip_t*>(payload);
        if(info&&info->esp_netif==sta&&info->ip_info.ip.addr){
            Link expecting=Link::Associating;
            stationLink.compare_exchange_strong(expecting,Link::Assigned);
        }
    }
}
// Discard stale events from a previous attempt. Establish identity and
// address on the actual station before saving or notifying network services.
bool matches(const Profile& p){
    if(stationLink.load()!=Link::Assigned)return false;
    esp_netif_ip_info_t local{};
    wifi_ap_record_t record{};
    return esp_netif_get_ip_info(sta,&local)==ESP_OK && local.ip.addr &&
           esp_wifi_sta_get_ap_info(&record)==ESP_OK &&
           !strncmp(reinterpret_cast<const char*>(record.ssid),p.name,32) &&
           stationLink.load()==Link::Assigned;
}
bool initialize(){
    if(initialized)return true;
    // Keep the vendor's station name and association details off the serial console.
    esp_log_level_set("wifi",ESP_LOG_NONE);
    esp_log_level_set("wifi_init",ESP_LOG_NONE);
    esp_log_level_set("wpa",ESP_LOG_NONE);
    static bool net=false,loop=false,driver=false,events=false;
    if(!net){if(esp_netif_init()!=ESP_OK)return false;net=true;}
    if(!loop){if(esp_event_loop_create_default()!=ESP_OK)return false;loop=true;}
    if(!sta)sta=esp_netif_create_default_wifi_sta();
    if(!ap)ap=esp_netif_create_default_wifi_ap();
    if(!sta||!ap)return false;
    if(!driver){
        wifi_init_config_t cfg=WIFI_INIT_CONFIG_DEFAULT();
        cfg.nvs_enable=0;
        if(esp_wifi_init(&cfg)!=ESP_OK)return false;
        driver=true;
    }
    if(esp_wifi_set_storage(WIFI_STORAGE_RAM)!=ESP_OK)return false;
    if(!events){
        if(esp_event_handler_register(WIFI_EVENT,ESP_EVENT_ANY_ID,event,nullptr)!=ESP_OK)return false;
        events=true;
    }
    if(esp_event_handler_register(IP_EVENT,ESP_EVENT_ANY_ID,event,nullptr)!=ESP_OK)return false;
    initialized=true;
    return true;
}
bool setStation(const Profile& p){
    wifi_config_t cfg{};
    memcpy(cfg.sta.ssid,p.name,strlen(p.name));
    memcpy(cfg.sta.password,p.password,strlen(p.password));
    cfg.sta.threshold.authmode=*p.password?WIFI_AUTH_WPA2_PSK:WIFI_AUTH_OPEN;
    cfg.sta.pmf_cfg.capable=true;
    const bool ok=esp_wifi_set_config(WIFI_IF_STA,&cfg)==ESP_OK;
    portal::wipe(&cfg,sizeof cfg);
    return ok;
}
bool startRadio(){
    if(esp_wifi_start()!=ESP_OK)return false;
    on=true;
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    return true;
}
bool stopRadio(){
    if(on){
        const esp_err_t rc=esp_wifi_stop();
        if(rc!=ESP_OK && rc!=ESP_ERR_WIFI_NOT_STARTED)return false;
    }
    on=false;
    clearLink();
    retry={};
    return true;
}
bool restoreStation(){
    if(!saved.count)return true;
    return initialize() && esp_wifi_set_mode(WIFI_MODE_STA)==ESP_OK && startRadio();
}
bool associate(const Profile& profile){
    clearLink();
    if(!setStation(profile))return false;
    stationLink.store(Link::Associating);
    if(esp_wifi_connect()==ESP_OK)return true;
    clearLink();
    return false;
}
void autoConnect(int64_t now){
    if(!saved.count||online())return;
    if(retry.waiting){
        const auto& current=saved.entries[retry.index];
        if(matches(current)){
            // A failed recency write must not break a working connection.
            if(!saved.remember(current,storeBook))
                ESP_LOGW(tag,"Network order could not be updated");
            retry={};
            confirmLink();
            return;
        }
        if(stationLink.load()!=Link::Down&&now<retry.at)return;
        esp_wifi_disconnect();
        clearLink();
        retry.reject(now,saved.count);
        return;
    }
    if(now<retry.at)return;
    if(!on&&!restoreStation()){retry.at=now+30*second;return;}
    // A different remembered router needs a fresh location and forecast.
    if(retry.index!=0)snow::stationReady(false);
    if(associate(saved.entries[retry.index]))retry.begin(now);
    else retry.reject(now,saved.count);
}
void startServices(int64_t now){
    if(!servicesStarted && now>=serviceAt){
        servicesStarted=snow::startServices(key,autoIp)==ESP_OK;
        serviceAt=now+10*second;
        if(servicesStarted)portal::wipe(key,sizeof key);
    }
}
void publish(const Status& s){
    portENTER_CRITICAL(&lock);
    view=s;
    portEXIT_CRITICAL(&lock);
}
bool nonblock(int fd){
    return fcntl(fd,F_SETFL,O_NONBLOCK)==0;
}
int listenLocal(){
    struct ifreq iface{};
    if(esp_netif_get_netif_impl_name(ap,iface.ifr_name)!=ESP_OK||!iface.ifr_name[0])return -1;
    int fd=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if(fd<0)return -1;
    sockaddr_in host{};
    host.sin_family=AF_INET;
    host.sin_addr.s_addr=htonl(apAddress);
    host.sin_port=htons(80);
    int yes=1;
    if(setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof yes)!=0||
       setsockopt(fd,SOL_SOCKET,SO_BINDTODEVICE,&iface,sizeof iface)!=0||
       bind(fd,reinterpret_cast<sockaddr*>(&host),sizeof host)!=0||
       listen(fd,2)!=0||!nonblock(fd)){
        close(fd);
        return -1;
    }
    return fd;
}
void leave(){
    if(listener>=0){close(listener);listener=-1;}
    const bool success=phase==Phase::Stored;
    phase=Phase::Idle;expiry=0;
    publish({});
    portal::wipe(&candidate,sizeof candidate);
    if(success&&online()&&esp_wifi_set_mode(WIFI_MODE_STA)==ESP_OK){
        // Station transition in worker restarts SNTP after AP shutdown.
    }else{
        stopRadio();
        if(initialized)esp_wifi_set_mode(WIFI_MODE_STA);
        if(!restoreStation())retry.at=esp_timer_get_time()+30*second;
    }
    ESP_LOGI(tag,"Setup closed; saved=%d",success);
}
bool enter(){
    if(!initialize())return false;
    // Run STA before drawing entropy. Configure WPA2 before starting AP mode.
    if(!on && (esp_wifi_set_mode(WIFI_MODE_STA)!=ESP_OK||!startRadio()))return false;
    Status info{};
    strcpy(info.ap,apName);
    for(int n=0;n<10;){
        uint32_t r=esp_random();
        if(r<4294967290u)info.code[n++]=char('0'+r%10);
    }
    stopRadio();
    wifi_config_t cfg{};
    memcpy(cfg.ap.ssid,apName,sizeof apName);
    memcpy(cfg.ap.password,info.code,11);
    cfg.ap.ssid_len=sizeof(apName)-1;
    cfg.ap.authmode=WIFI_AUTH_WPA2_PSK;
    cfg.ap.max_connection=1;
    cfg.ap.channel=1;
    cfg.ap.pmf_cfg.capable=true;
    const bool configured=esp_wifi_set_mode(WIFI_MODE_APSTA)==ESP_OK &&
        esp_wifi_set_config(WIFI_IF_AP,&cfg)==ESP_OK;
    portal::wipe(&cfg,sizeof cfg);
    expiry=esp_timer_get_time()+299*second;
    if(!configured||!startRadio()){portal::wipe(&info,sizeof info);return false;}
    for(int n=0;n<50 && !esp_netif_is_netif_up(ap);++n)vTaskDelay(pdMS_TO_TICKS(20));
    esp_netif_ip_info_t local{};
    if(esp_netif_is_netif_up(ap)&&esp_netif_get_ip_info(ap,&local)==ESP_OK&&
       ntohl(local.ip.addr)==apAddress)listener=listenLocal();
    if(listener<0){portal::wipe(&info,sizeof info);return false;}
    phase=Phase::Idle;
    info.active=true;
    info.seconds=299;
    publish(info);
    portal::wipe(&info,sizeof info);
    ESP_LOGI(tag,"Setup active, WPA2, AP only");
    return true;
}
bool writable(int64_t end){
    return !clicks.load()&&esp_timer_get_time()<end&&esp_timer_get_time()<expiry;
}
bool sendAll(int fd,const char* data,size_t n,int64_t end){
    while(n&&writable(end)){
        int r=send(fd,data,n,0);
        if(r>0){n-=r;data+=r;}
        else if(r<0 && (errno==EWOULDBLOCK||errno==EAGAIN))vTaskDelay(pdMS_TO_TICKS(5));
        else return false;
    }
    return n==0;
}
void reply(int fd,const char* body,const char* result="200 OK",bool page=false){
    char header[640];
    int count=snprintf(header,sizeof header,
        "HTTP/1.1 %s\r\nConnection: close\r\nContent-Type: %s; charset=utf-8\r\n"
        "Content-Length: %u\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\n"
        "X-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n"
        "Cross-Origin-Resource-Policy: same-origin\r\n"
        "Content-Security-Policy: default-src 'none'; connect-src 'self'; script-src 'unsafe-inline'; "
        "style-src 'unsafe-inline'; form-action 'none'; base-uri 'none'; frame-ancestors 'none'\r\n\r\n",
        result,page?"text/html":"text/plain",unsigned(strlen(body)));
    int64_t end=esp_timer_get_time()+400000;
    if(count>0&&count<int(sizeof header)&&sendAll(fd,header,count,end))
        sendAll(fd,body,strlen(body),end);
}
void serve(int fd,char* bytes,size_t cap){
    size_t used=0,header=0,length=0;
    portal::Route route=portal::Reject;
    const auto end=esp_timer_get_time()+1250000;
    while(used<cap-1&&writable(end)){
        int n=recv(fd,bytes+used,cap-1-used,0);
        if(n<0&&(errno==EWOULDBLOCK||errno==EAGAIN)){vTaskDelay(pdMS_TO_TICKS(5));continue;}
        if(n<=0)return;
        used+=n;
        bytes[used]=0;
        if(!header){
            auto* split=strstr(bytes,"\r\n\r\n");
            if(!split)continue;
            header=split-bytes+4;
            split[2]=0;
            route=portal::parse(bytes,length);
            if(route==portal::Reject){reply(fd,"denied","403 Forbidden");return;}
        }
        if(used<header+length)continue;
        if(used!=header+length)break;
        if(route==portal::Home){reply(fd,portal::page,"200 OK",true);return;}
        if(route==portal::Check||phase==Phase::Pending||phase==Phase::Checking||phase==Phase::Stored){
            reply(fd,phaseText());return;
        }
        if(!portal::decode(reinterpret_cast<uint8_t*>(bytes+header),length,candidate))break;
        phase=Phase::Pending;
        reply(fd,"checking","202 Accepted");
        tryAt=esp_timer_get_time()+400000;
        return;
    }
    reply(fd,"invalid","400 Bad Request");
}
void pollPage(){
    sockaddr_in who{};
    socklen_t size=sizeof who;
    int client=accept(listener,reinterpret_cast<sockaddr*>(&who),&size);
    if(client<0)return;
    uint32_t address=ntohl(who.sin_addr.s_addr);
    if(who.sin_family==AF_INET&&address>apAddress&&address<0xc0a804ffu&&nonblock(client)){
        constexpr size_t capacity=2304;
        auto *request=static_cast<char*>(heap_caps_calloc(capacity,1,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
        if(request){
            serve(client,request,capacity);
            portal::wipe(request,capacity);
            heap_caps_free(request);
        }
    }
    close(client);
}
void failed(Phase reason){
    esp_wifi_disconnect();
    clearLink();
    portal::wipe(&candidate,sizeof candidate);
    phase=reason;
    ESP_LOGI(tag,"Setup did not complete; ready for retry");
}
void checkAttempt(int64_t now){
    if(phase==Phase::Pending && now>=tryAt){
        if(!associate(candidate)){failed(Phase::Failed);return;}
        tryUntil=now+22*second;
        phase=Phase::Checking;
    }
    if(phase==Phase::Checking){
        if(matches(candidate)){
            if(!saved.remember(candidate,storeBook)){failed(Phase::StorageError);return;}
            confirmLink();
            retry={};
            phase=Phase::Stored;
            portal::wipe(&candidate,sizeof candidate);
            closeAt=now+2*second;
            return;
        }
        if(now>=tryUntil)failed(Phase::Failed);
    }
}
void worker(void*){
    readSaved();
    bool link=false,parking=false;
    for(;;){
        // A live setup portal retains its original timeout and HTTP exchanges.
        // The worker remains the sole owner of radio transitions and retries.
        if(listener<0 && power.load()!=Power::Awake){
            parking=true;
            link=false;
            if(!snow::pauseServices() || !stopRadio()){
                ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(100));
                continue;
            }
            if(servicesStarted)esp_sntp_stop();
            Power expected=Power::Requested;
            if(power.compare_exchange_strong(expected,Power::Parked)){
                ESP_LOGI(tag,"standby radio=off");
                while(power.load()==Power::Parked)
                    ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
            }
            continue;
        }
        if(parking){
            parking=false;
            ESP_LOGI(tag,"standby radio=resume");
        }
        if(clicks.exchange(0)&1u){
            if(listener>=0)leave();
            else if(!enter()){
                ESP_LOGW(tag,"Setup could not start");
                leave();
            }
        }
        int64_t now=esp_timer_get_time();
        if(listener>=0){
            if(now>=expiry || (phase==Phase::Stored&&now>=closeAt)){leave();continue;}
            portENTER_CRITICAL(&lock);
            view.seconds=int((expiry-now+second-1)/second);
            portEXIT_CRITICAL(&lock);
            checkAttempt(now);
            pollPage();
        }else {
            autoConnect(now);
            const bool up=online();
            if(up!=link){
                link=up;
                snow::stationReady(up);
                if(up&&servicesStarted)esp_netif_sntp_start();
            }
            if(up)startServices(now);
        }
        if(listener>=0&&link){link=false;snow::stationReady(false);}
        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(listener>=0?25:180));
    }
}
}
void init(bool nvsOK){
    if(!nvsOK||xTaskCreatePinnedToCore(worker,"provision",7168,nullptr,3,&owner,0)!=pdPASS)
        ESP_LOGW(tag,"Offline mode, setup unavailable");
}
void setStandby(bool asleep){
    if(asleep){
        Power expected=Power::Awake;
        if(!power.compare_exchange_strong(expected,Power::Requested))return;
    }else if(power.exchange(Power::Awake)==Power::Awake)return;
    if(owner)xTaskNotifyGive(owner);
}
bool standbyReady(){
    const Power state=power.load();
    return state==Power::Parked || (!owner && state==Power::Requested);
}
void toggle(){clicks.fetch_add(1);}
Status status(){
    portENTER_CRITICAL(&lock);
    Status s=view;
    portEXIT_CRITICAL(&lock);
    s.connected=online();
    s.synced=snow::services().sync==snow::Sync::Online;
    return s;
}
}
