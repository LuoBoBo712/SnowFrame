// Offline exercise of production gallery.cpp with the renderer and ESP APIs
// substituted in this translation unit. No files, radio or hardware are used.
#include "settings_host.h"
#include <cstdlib>
#include <initializer_list>
#include "scenecard.h"
#include "frame.h"

namespace {
using Card=gallery::Card;
Card namchaCard=Card::Checking,card=Card::Checking,closeCard=Card::Checking;
constexpr auto meiliCard=Card::Ready;
const unsigned char closePack[]={0},packed[]={1},eastPack[]={2},namchaPack[]={3};
int applied=-1,draws=0;
bool loseClose=false,rejectClose=false;
}
namespace scenecard {
// Clock regression uses an immediate TF result. tests/lazy48 covers
// the production worker, cancellation and real renderer bindings.
void request(int){}
void requestProbe(){}
void cancel(){}
void release(){}
bool finished(){return true;}
unsigned freePSRAM(){return 0;}

gallery::Card worldStatus(int){return Card::Missing;}
gallery::Card everestStatus(){return Card::Missing;}
const unsigned char* everestData(){return nullptr;}
gallery::Card closeStatus(){return closeCard;}
const unsigned char* closeData(){
    assert(closeCard==Card::Ready);
    if(loseClose){closeCard=Card::Checking;return nullptr;}
    return closePack;
}
gallery::Card namchaStatus(){return namchaCard;}
const unsigned char* namchaData(){assert(namchaCard==gallery::Card::Ready);return namchaPack;}
gallery::Card status(){return card;}
gallery::Card meiliStatus(){return meiliCard;}
const unsigned char* meiliData(){assert(meiliCard==gallery::Card::Ready);return eastPack;}
const unsigned char* data(){assert(card==gallery::Card::Ready);return packed;}
}
namespace snow {
bool selectWorld(int,const unsigned char*){std::abort();}
bool selectNamcha(const unsigned char* data){assert(data==namchaPack);applied=3;++draws;setSite(true);return true;}
bool selectWide(bool wide,const unsigned char* data){
    assert(wide && data==packed);
    applied=1;++draws;setSite(false);return true;
}
bool selectClose(const unsigned char* data){
    assert(data==closePack);
    if(rejectClose)return false;
    applied=0;++draws;setSite(false);return true;
}
bool selectMeili(const unsigned char* data){
    assert(data==eastPack);applied=2;++draws;setSite(false,true);return true;
}
}
#define ESP_LOGI(tag,...) (void)sizeof(std::printf(__VA_ARGS__))
#include "../board/main/gallery.cpp"

bool tick(){
    bool changed=gallery::service(nowUs);
    if(gallery::loading())changed=gallery::service(nowUs)||changed;
    assert(!gallery::loading());
    return changed;
}
void check(int scene){
    auto s=gallery::status();
    assert(s.card==card && s.meiliCard==meiliCard && s.closeCard==closeCard);
    assert(s.far==(scene==1) && s.meili==(scene==2) && applied==scene);
    assert((snow::isNamcha==s.namcha&&snow::isMeili==s.meili) && writes==0);
    assert(s.namcha==(scene==3)&&s.namchaCard==namchaCard);
    const int before=draws,n=writes;
    assert(!tick() && draws==before && writes==n);
}
static_assert(gallery::cycleMs==30000);
void checkSolarCycle(int firstDay){
    assert(!gallery::status().demo);
    gallery::setDemo(true);assert(tick());
    for(int day=firstDay;day<firstDay+365;++day){
        auto e=snow::events(day);
        bool rise=false,noon=false,fall=false;
        int wraps=0,previous=-1;
        for(unsigned ms=0;ms<gallery::cycleMs;ms+=20){
            const auto t=nowUs+1000LL*ms;
            int sec=gallery::lightTime(day,12345,t);
            assert(sec>=0 && sec<86400 && sec==gallery::lightTime(day,12345,t+gallery::cycleMs*1000LL));
            if(snow::isNamcha)assert(sec==gallery::demoSecond(snow::namchaSpringDay,ms));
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
    gallery::setDemo(false);assert(tick());
    printf("%s demo: 365 dates x 1500 ticks, first light, noon, last light and one midnight wrap per 30 seconds passed\n",snow::isMeili?"Meili":snow::isNamcha?"Namcha":applied?"Wide":"Close");
}
void checkIdleClock(int firstDay){
    using namespace gallery;
    assert(!status().demo);
    for(int d:{0,90,180,270}){
        int day=firstDay+d;
        auto t=snow::events(day);
        int last=-1;
        for(int second=0;second<86400;second++){
            const int tick=lightTime(day,second,nowUs);
            assert(tick>=last && tick<=second && second-tick<10);
            if(second<=t.morning || second>=t.evening)assert(tick==second);
            else if(std::abs(second-t.noon)<3*3600)assert(tick==second/10*10);
            last=tick;
        }
    }
}
int main(){
    using namespace gallery;
    constexpr int day=snow::defaultDay;
    // No NVS APIs are linked for scene selection. A fresh or upgraded board
    // enters Meili before the first TF check and stays there as files appear.
    init(true);assert(status().meili && tick());check(2);
    for(auto state:{Card::Checking,Card::Missing,Card::Error}){
        namchaCard=card=closeCard=state;
        selectNamcha();gallery::select(false);gallery::select(true);
        assert(!tick());check(2);
    }
    closeCard=card=namchaCard=Card::Ready;
    assert(!tick());check(2);
    checkIdleClock(day);checkSolarCycle(day);

    // All TF scenes follow the same fallback path. A transient check can
    // use the previously verified buffer. Missing, corrupted and recovered
    // cards can switch without a reboot. The selected peak is session-local.
    for(int i:{0,1,3}){
        auto& state=i==3?namchaCard:i==1?card:closeCard;
        auto pick=[&](){if(i==3)selectNamcha();else gallery::select(i==1);};
        pick();assert(tick());check(i);
        checkIdleClock(day);checkSolarCycle(day);
        state=Card::Checking;assert(!tick());check(i);
        state=Card::Error;assert(tick());check(2);
        state=Card::Ready;assert(tick());check(i);
        state=Card::Missing;assert(tick());check(2);
        selectMeili();assert(!tick());check(2);
        state=Card::Ready;assert(!tick());check(2);
        pick();assert(tick());check(i);
        setDemo(true);assert(tick());assert(status().demo);
        init(i!=3);assert(tick());check(2);
        assert(!status().demo && !snow::animateSun);
    }
    puts("All four scenes: four season samples x 86400 s idle timing, one-second twilight/night and ten-second daytime updates, no backwards clock steps");
    // A file can disappear between a touch event and a frame boundary,
    // including between observing Ready and acquiring the published bytes.
    selectNamcha();assert(tick());check(3);
    gallery::select(false);loseClose=true;assert(tick());check(2);
    loseClose=false;closeCard=Card::Ready;assert(tick());check(0);
    gallery::select(true);card=Card::Missing;assert(tick());check(2);
    card=Card::Ready;assert(tick());check(1);
    rejectClose=true;gallery::select(false);assert(tick());check(2);
    rejectClose=false;check(2);

    // Retain the phase of a live demo when changing peaks.
    gallery::select(false);assert(tick());check(0);
    setDemo(true);assert(tick());
    const int target=snow::events(day).noon;
    unsigned noonMs=0;
    while(noonMs<cycleMs && demoSecond(day,noonMs)!=target)++noonMs;
    assert(noonMs<cycleMs);
    nowUs+=noonMs*1000LL;
    int noon=lightTime(day,12345,nowUs);
    assert(noon==snow::events(day).noon);
    selectMeili();assert(tick());check(2);
    assert(lightTime(day,12345,nowUs)==snow::events(day).noon);
    assert(noon!=lightTime(day,12345,nowUs));
    gallery::select(true);assert(tick());check(1);
    assert(noon==lightTime(day,12345,nowUs));
    setDemo(false);assert(tick());assert(lightTime(day,12345,nowUs)==12345);
    init(false);assert(tick());check(2);
    puts("Scene selection: internal Meili on every boot, independent TF fallback and recovery, no NVS writes, null/rejected payloads, same-day demo site changes passed");
}
