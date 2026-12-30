#include "gallery.h"
#include "gallery_time.h"
#include "scenecard.h"
#include "frame.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <atomic>
namespace gallery {
namespace {
std::atomic<bool> requestedDemo{false}, running{false};
std::atomic<int> selection{-1}, selected{-1};
// Only service() changes these, between frames. selected stays on the
// last visible view during a switch (including a TF-to-TF transition).
int preferred=Meili, pending=-1;
bool superseded=false;
long long startUs=0, switchStart=0;
}
Card availability(int scene){
    if(scene>=Everest)return scenecard::worldStatus(scene);
    switch(scene){
    case Close:return scenecard::closeStatus();
    case Wide:return scenecard::status();
    case Namcha:return scenecard::namchaStatus();
    case Meili:return scenecard::meiliStatus();
    default:return Card::Missing;
    }
}
namespace {
bool apply(int scene,const unsigned char* bytes){
    if(!bytes)return false;
    if(scene>=Everest)return snow::selectWorld(scene,bytes);
    switch(scene){
    case Close:return snow::selectClose(bytes);
    case Wide:return snow::selectWide(true,bytes);
    case Namcha:return snow::selectNamcha(bytes);
    default:return snow::selectMeili(bytes);
    }
}
}
void init(bool){
    // A choice is local to this session. Leave all legacy NVS keys intact.
    preferred=Meili;
    pending=-1;
    selected.store(-1);
    selection.store(-1);
    requestedDemo.store(false);
    running.store(false);
    snow::animateSun=false;
}
void setDemo(bool on){requestedDemo.store(on);}
void select(bool far){
    const int scene=far?Wide:Close;
    if(availability(scene)==Card::Ready)selection.store(scene);
}
void selectMeili(){
    if(scenecard::meiliStatus()==Card::Ready)selection.store(Meili);
}
void selectNamcha(){
    if(scenecard::namchaStatus()==Card::Ready)selection.store(Namcha);
}
void selectScene(int index){
    if(index>=0 && index<=31 && availability(index)==Card::Ready)selection.store(index);
}
void selectEverest(){
    if(scenecard::everestStatus()==Card::Ready)selection.store(Everest);
}
Status status(){
    const int scene=selected.load();
    return {running.load(),scene==Wide,scenecard::status(),scene==Meili||scene<0,
            scenecard::meiliStatus(),scene==Namcha,scenecard::namchaStatus(),scenecard::closeStatus(),
            scene>=Everest,scenecard::everestStatus(),scene<0?int(Meili):scene};
}
bool loading(){return pending>=0;}
void probe(){
    // Refreshing a failed entry must not change scenes by itself.
    if(!loading() && selected.load()==Meili && availability(preferred)!=Card::Ready)
        preferred=Meili;
    scenecard::requestProbe();
}
static bool publish(int scene){
    selected.store(scene);
    ESP_LOGI("gongga","gallery active=%s source=%s switch_ms=%u freePSRAM=%u KiB scene=%d",
        scene>=Everest?"everest":scene==Namcha?"namcha":scene==Meili?"meili":scene==Wide?"wide":"close",
        scene==Meili?"internal":"TF",unsigned((esp_timer_get_time()-switchStart)/1000),
        scenecard::freePSRAM(),scene);
    return true;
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
    if(next>=0)preferred=next;
    if(loading()){
        if(preferred!=pending){
            superseded=true;
            scenecard::cancel();
        }
        if(!scenecard::finished())return changed;
        const int scene=pending;
        pending=-1;
        if(!superseded && availability(scene)==Card::Ready){
            const auto* bytes=scene>=Everest?scenecard::everestData():scene==Namcha?scenecard::namchaData():
                              scene==Wide?scenecard::data():scenecard::closeData();
            if(apply(scene,bytes))return publish(scene);
            // Bad renderer header, busy audio or insufficient PSRAM. Do
            // not continuously retry. A manual selection can try again.
            if(bytes || availability(scene)==Card::Ready)preferred=Meili;
        }
        // Still bound to Meili. Dispose of any unconsumed result before
        // queuing a newer request, even if the choice changed twice.
        scenecard::release();
    }else{
        const int previous=selected.load();
        const auto card=availability(preferred);
        if(previous==preferred && (card==Card::Ready || card==Card::Checking))return changed;
        if(previous==Meili && card!=Card::Ready)return changed;
        switchStart=esp_timer_get_time();
        // Both column producers have joined. Detach every renderer
        // reference to the old pack BEFORE returning memory to the heap.
        // No intermediate frame is drawn while the loader owns the slot.
        if(previous!=Meili){
            if(!apply(Meili,scenecard::meiliData()))return changed;
            scenecard::release();
        }
    }
    if(preferred==Meili || availability(preferred)!=Card::Ready)return publish(Meili);
    pending=preferred;
    superseded=false;
    scenecard::request(pending);
    return changed;
}
int lightTime(int day,int actualSecond,long long nowUs){
    if(!running.load()){
        // Keep stars and twilight moving on every site, even on a winter
        // afternoon. Recompute these bounds only on a site or date change.
        static int date=-1,morning=0,evening=0;
        static unsigned site=0;
        day=snow::lightDay(day);
        if(date!=day || site!=snow::siteIndex()){
            date=day;site=snow::siteIndex();
            // Align to whole ten-second ticks so the clock never backs up.
            morning=(int(snow::crossing(day,false,3.0))/10+1)*10;
            evening=int(snow::crossing(day,true,3.0))/10*10;
        }
        return actualSecond<morning||actualSecond>=evening?actualSecond:actualSecond/10*10;
    }
    // Retain sub-second pacing without ever changing the device clock.
    unsigned ms=unsigned(((nowUs-startUs)/1000)%cycleMs);
    return demoSecond(day,ms);
}
}
