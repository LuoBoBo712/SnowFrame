#include "gallery.h"
#include "gallery_time.h"
#include "scenecard.h"
#include "frame.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <atomic>
namespace gallery {
namespace {
// Keep the original "wide" key untouched for older Gongga firmware.
// Honor earlier choices. Fresh boards prefer Meili when the card is valid.
enum Scene : int {Close=0, Wide=1, Meili=2};
std::atomic<bool> requestedDemo{false}, running{false};
std::atomic<int> selection{-1}, selected{-1};
bool remember=false;
int preferred=Meili;
long long startUs=0;
void save(int scene){
    if(!remember)return;
    nvs_handle_t h;
    if(nvs_open("snow",NVS_READWRITE,&h)!=ESP_OK)return;
    const bool ok=nvs_set_u8(h,"scene",uint8_t(scene))==ESP_OK && nvs_commit(h)==ESP_OK;
    nvs_close(h);
    ESP_LOGI("gongga","gallery saved=%d scene=%d",ok,scene);
}
}
void init(bool enabled){
    remember=enabled;
    preferred=Meili;
    nvs_handle_t h;
    if(enabled && nvs_open("snow",NVS_READONLY,&h)==ESP_OK){
        uint8_t v=0;
        if(nvs_get_u8(h,"scene",&v)==ESP_OK){
            if(v<=Meili)preferred=v;
        }else if(nvs_get_u8(h,"wide",&v)==ESP_OK && v<=1){
            preferred=v?Wide:Close;
        }
        nvs_close(h);
    }
}
void setDemo(bool on){requestedDemo.store(on);}
void select(bool far){
    if(!far||scenecard::status()==Card::Ready)selection.store(far?Wide:Close);
}
void selectMeili(){
    if(scenecard::meiliStatus()==Card::Ready)selection.store(Meili);
}
Status status(){
    const int scene=selected.load();
    return {running.load(),scene==Wide,scenecard::status(),scene==Meili,scenecard::meiliStatus()};
}
bool service(long long nowUs){
    bool changed=false;
    const bool on=requestedDemo.load();
    if(on!=running.load()){
        startUs=nowUs;
        running.store(on);
        snow::animateSun=on;
        changed=true;
        ESP_LOGI("gongga","gallery demo=%d cycle_ms=%u",on,cycleMs);
    }
    const int next=selection.exchange(-1);
    if(next>=0 && next!=preferred){
        preferred=next;
        save(preferred);
    }
    const auto card=preferred==Meili?scenecard::meiliStatus():
                    preferred==Wide?scenecard::status():Card::Ready;
    // A rescan never invalidates the already published, immutable buffer.
    if(card==Card::Checking && selected.load()>=0)return changed;
    const unsigned char* bytes=nullptr;
    if(card==Card::Ready){
        if(preferred==Meili)bytes=scenecard::meiliData();
        else if(preferred==Wide)bytes=scenecard::data();
    }
    // Fallback is temporary. Only an explicit selection overwrites the saved scene.
    const int scene=bytes ? preferred : Close;
    if(scene!=selected.load()){
        auto t=esp_timer_get_time();
        if(scene==Meili ? snow::selectMeili(bytes) : snow::selectWide(scene==Wide,bytes)){
            selected.store(scene);
            changed=true;
            ESP_LOGI("gongga","gallery active=%s source=%s switch_ms=%u",
                scene==Meili?"meili":scene==Wide?"wide":"close",
                scene==Close?"internal":"TF",unsigned((esp_timer_get_time()-t)/1000));
        }
    }
    return changed;
}
int lightTime(int day,int actualSecond,long long nowUs){
    if(!running.load())return actualSecond/10*10;
    // Retain sub-second pacing without ever changing the device clock.
    unsigned ms=unsigned(((nowUs-startUs)/1000)%cycleMs);
    return demoSecond(day,ms);
}
}
