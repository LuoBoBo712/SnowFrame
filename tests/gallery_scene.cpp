// Offline exercise of production gallery.cpp with the renderer and ESP APIs
// substituted in this translation unit. No files, radio or hardware are used.
#include "settings_host.h"
#include <cstdlib>
#include "scenecard.h"
#include "frame.h"

namespace {
int saved=-1,legacy=-1;
gallery::Card card=gallery::Card::Checking;
gallery::Card meiliCard=gallery::Card::Checking;
const unsigned char packed[]={1},eastPack[]={2};
int applied=-1;
int draws=0;
}
int nvs_get_u8(int h,const char* key,uint8_t* out){
    assert(h==NVS_READONLY);
    if(!std::strcmp(key,"wide")){
        if(legacy<0)return 1;
        *out=uint8_t(legacy);return ESP_OK;
    }
    assert(!std::strcmp(key,"scene"));
    if(saved<0)return 1;
    *out=uint8_t(saved);return ESP_OK;
}
int nvs_set_u8(int h,const char* key,uint8_t value){
    assert(h==NVS_READWRITE && !std::strcmp(key,"scene"));
    assert(value<=2);
    saved=value;++writes;return ESP_OK;
}
namespace scenecard {
gallery::Card status(){return card;}
gallery::Card meiliStatus(){return meiliCard;}
const unsigned char* meiliData(){assert(meiliCard==gallery::Card::Ready);return eastPack;}
const unsigned char* data(){assert(card==gallery::Card::Ready);return packed;}
}
namespace snow {
bool selectWide(bool wide,const unsigned char* data){
    assert(data==(wide?packed:nullptr));
    applied=wide?1:0;++draws;setSite(false);return true;
}
bool selectMeili(const unsigned char* data){
    assert(data==eastPack);applied=2;++draws;setSite(true);return true;
}
}
#define ESP_LOGI(tag,...) (void)sizeof(std::printf(__VA_ARGS__))
#include "../board/main/gallery.cpp"

void check(int scene, int choice){
    auto s=gallery::status();
    assert(s.card==card && s.meiliCard==meiliCard);
    assert(s.far==(scene==1) && s.meili==(scene==2) && applied==scene);
    assert(snow::isMeili==s.meili && saved==choice);
    const int before=draws,n=writes;
    assert(!gallery::service(nowUs) && draws==before && writes==n);
}
static_assert(gallery::cycleMs==30000);
void checkMeiliCycle(int firstDay){
    assert(snow::isMeili && !gallery::status().demo);
    gallery::setDemo(true);assert(gallery::service(nowUs));
    for(int day=firstDay;day<firstDay+365;++day){
        auto e=snow::events(day);
        bool rise=false,noon=false,fall=false;
        int wraps=0,previous=-1;
        for(unsigned ms=0;ms<gallery::cycleMs;ms+=20){
            const auto t=nowUs+1000LL*ms;
            int sec=gallery::lightTime(day,12345,t);
            assert(sec>=0 && sec<86400 && sec==gallery::lightTime(day,12345,t+gallery::cycleMs*1000LL));
            assert(sec==gallery::demoSecond(day,ms)); // No slow clock quantization.
            if(previous>=0){
                int step=(sec-previous+86400)%86400;
                assert(step>0 && step<1000);
            }
            if(previous>sec)++wraps;
            previous=sec;
            if(std::abs(sec-e.first)<25)rise=true;
            if(sec==e.noon)noon=true;
            if(std::abs(sec-e.last)<25)fall=true;
        }
        assert(rise && noon && fall && wraps==1);
    }
    gallery::setDemo(false);assert(gallery::service(nowUs));
    puts("Meili demo: 365 dates x 1500 ticks, first light, noon, last light and one midnight wrap per 30 seconds passed");
}
int main(){
    using namespace gallery;
    constexpr int day=snow::defaultDay;
    // Cold boot starts with the built-in scene during independent file scans.
    init(true);assert(service(nowUs));check(0,-1);
    for(auto state:{Card::Checking,Card::Missing,Card::Error}){
        meiliCard=state;
        selectMeili();assert(!service(nowUs));check(0,-1);
    }
    meiliCard=Card::Ready;assert(service(nowUs));
    check(2,-1);assert(!status().demo && writes==0);
    checkMeiliCycle(day);
    // Setting "wide" on an old board must work until explicitly overwritten
    // by the newer "scene" key. There is never an implicit NVS migration.
    card=Card::Ready;
    legacy=1;init(true);assert(service(nowUs));check(1,-1);
    legacy=0;init(true);assert(service(nowUs));check(0,-1);
    legacy=-1;init(true);assert(service(nowUs));check(2,-1);
    assert(writes==0);
    card=Card::Missing;
    gallery::select(true);assert(!service(nowUs));check(2,-1);
    gallery::select(false);assert(service(nowUs));check(0,0);
    init(true);assert(!service(nowUs));check(0,0);
    card=Card::Ready;
    gallery::select(true);assert(service(nowUs));check(1,1);
    card=Card::Missing;
    init(true);assert(service(nowUs));check(0,1);
    card=Card::Ready;
    assert(service(nowUs));check(1,1);
    card=Card::Error;
    assert(service(nowUs));check(0,1);
    gallery::select(false);assert(!service(nowUs));check(0,0);
    card=Card::Ready;
    assert(!service(nowUs));check(0,0);
    setDemo(true);assert(service(nowUs));
    // Locate solar noon without pinning the timeline's easing or tempo.
    const int target=snow::events(day).noon;
    unsigned noonMs=0;
    while(noonMs<cycleMs && demoSecond(day,noonMs)!=target)++noonMs;
    assert(noonMs<cycleMs);
    nowUs+=noonMs*1000LL;
    int noon=lightTime(day,12345,nowUs);
    assert(noon==snow::events(day).noon);
    selectMeili();assert(service(nowUs));check(2,2);
    assert(lightTime(day,12345,nowUs)==snow::events(day).noon);
    assert(noon!=lightTime(day,12345,nowUs));
    const auto savedWrites=writes;
    legacy=1;
    meiliCard=Card::Checking;assert(!service(nowUs));check(2,2);
    meiliCard=Card::Error;assert(service(nowUs));check(0,2);
    init(true);assert(!service(nowUs));check(0,2);
    meiliCard=Card::Ready;assert(service(nowUs));check(2,2);
    meiliCard=Card::Missing;assert(service(nowUs));check(0,2);
    meiliCard=Card::Ready;assert(service(nowUs));check(2,2);
    assert(savedWrites==writes);
    legacy=-1;
    init(true);assert(!service(nowUs));check(2,2);
    gallery::select(true);assert(service(nowUs));check(1,1);
    assert(noon==lightTime(day,12345,nowUs));
    setDemo(false);assert(service(nowUs));assert(lightTime(day,12345,nowUs)==12340);
    meiliCard=Card::Missing;init(true);assert(!service(nowUs));check(1,1);
    selectMeili();assert(!service(nowUs));check(1,1);
    meiliCard=Card::Ready;
    saved=255;init(true);assert(service(nowUs));check(2,255);
    saved=0;init(false);assert(!service(nowUs));check(2,0);
    gallery::select(true);assert(service(nowUs));check(1,0);
    puts("gallery scene: first launch, both NVS formats, independent TF fallback/recovery, disabled NVS, same-day demo site changes passed");
}
