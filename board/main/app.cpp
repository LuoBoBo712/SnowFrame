#include "standby.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <unistd.h>
#include <fcntl.h>
#include "board.h"
#include "music.h"
#include "gallery.h"
#include "solar.h"
#include "cloud_clock.h"
#include "scenecard.h"
#include "follow.h"
#include "sensors.h"
#include "rotation.h"
#include "settings.h"
#include "menu_slide.h"
#include "provision.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_psram.h"
#include "esp_random.h"
#include "esp_log.h"
#include "nvs_flash.h"
esp_err_t IRAM_ATTR standby::slept(int64_t us,void*){
    // IDF also invokes this on short/rejected attempts. Ignore sub-ms periods.
    if(us>=1000){
        sleptMs.fetch_add((unsigned(us)+500)/1000,std::memory_order_relaxed);
        periods.fetch_add(1,std::memory_order_relaxed);
    }
    return ESP_OK;
}
namespace snow { void reportCosts(unsigned); }
namespace {
constexpr char tag[]="gongga";
using namespace snow;
constexpr int strips=Width/board::columns, slots=6;
constexpr int bufferBytes=board::stripPixels*sizeof(Pixel);
struct Slot {
    Pixel *data;
    StaticSemaphore_t a,b;
    SemaphoreHandle_t empty,full;
} ring[slots]{};
struct Frame {
    View pose;
    float wind;
    int light,opacity;
    Panel panel;
    bool menu;
    int q;
    bool measureMotion;
    slide::State sheet{};
    Pixel* snapshot=nullptr;
    bool refreshStrips=false;
    int solarDay=0;
};
Frame frame{};
TaskHandle_t helper=nullptr, sender=nullptr;
// Private handshakes cannot consume an unrelated driver notification.
// The immutable scene can change once both producers finish. The final
// DMA slots remain owned by SPI until its result queue has been drained.
StaticSemaphore_t launchStorage,drainStorage,paintStorage;
SemaphoreHandle_t launch=nullptr,drained=nullptr,painted=nullptr;
std::atomic<int> stage[3]{};
std::atomic<unsigned> runTest{0};
std::atomic<bool> sleepCheck{false},previewSlides{false};

struct Profile { unsigned strips[2],swap[2],overlay[2],queue,first,end; } stats;
bool profiling=false;
int64_t frameStart=0,completedUs=0;
bool inFlight=false;
// Only the render owner reads these counters. The DMA task publishes
// completedUs before giving drained. Count delivery, even with overlap.
struct Delivery {
    int64_t started=0,last=0,sum=0;
    unsigned count=0,worst=0,over=0,withPanel=0,gaps[101]{};
    bool panel=false;
    void measure(int64_t end){
        if(!profiling)return;
        unsigned d=unsigned(end-last);
        ++gaps[std::min(100u,(d+500)/1000)];
        withPanel+=panel;
        sum+=end-started;
        last=end;count++;worst=std::max(worst,d);over+=d>40000;
    }
} delivered;
void waitLast();
static_assert(board::columns==20);
static_assert(board::rotation::width==Width && Width==Height && slots==6 &&
              board::columns==board::rotation::columns);
constexpr int transferSlots=4;
static_assert(slots==transferSlots+2 && strips%transferSlots==0);
int activeSlots(){return sender ? transferSlots : 2;}
void compose(int i,Pixel* dst){
    // Both rotation workspaces are private PSRAM scratch buffers. DMA uses
    // only the four internal slots, in every orientation.
    Pixel* p=dst;
    if(frame.q&1)p=ring[sender?transferSlots+(i&1):1].data;
    int64_t t=profiling?esp_timer_get_time():0;
    const int x=board::startColumn(i,board::columns);
    const bool background=frame.snapshot?!frame.sheet.covers(x,board::columns):!frame.menu;
    if(frame.refreshStrips){
        // An individual producer owns each nonoverlapping cache strip.
        // The next frame cannot consume it before the painted barrier.
        prefs::paint(frame.snapshot+x*Height,x,board::columns,255,frame.sheet.page);
    }
    if(background){
        const bool footer=frame.opacity==255 || (frame.opacity==0 && frame.snapshot &&
            frame.sheet.page==prefs::Page::Music && frame.sheet.shown>=Height-weatherFooter);
        ESP_ERROR_CHECK(renderColumns(p,x,board::columns,frame.pose,frame.wind,true,
            frame.light,frame.solarDay,nullptr,footer,frame.measureMotion)?ESP_OK:ESP_ERR_INVALID_ARG);
        if(profiling){
            auto mark=esp_timer_get_time();
            stats.strips[i&1]+=mark-t;
            t=mark;
        }
        if(frame.opacity)paintPanel(p,x,board::columns,frame.panel,frame.opacity);
    }
    // Compose in logical orientation, before the byte swap and rotation.
    if(frame.snapshot){
        if(background && frame.opacity && x<449 && x+board::columns>393)
            prefs::paint(p,x,board::columns,frame.opacity);
        slide::blend(p,x,board::columns,frame.snapshot,frame.sheet,true);
    }
    else if(frame.menu || (frame.opacity&&x<449&&x+board::columns>393))
        prefs::paint(p,x,board::columns,frame.opacity,frame.sheet.page);
    if(profiling){
        auto mark=esp_timer_get_time();
        stats.overlay[i&1]+=mark-t;
        t=mark;
    }
    board::rotation::pack(dst,p,frame.q);
    if(profiling)stats.swap[i&1]+=esp_timer_get_time()-t;
}
void acquire(SemaphoreHandle_t s){
    // Never overwrite a buffer on a missed wakeup. Check the ownership
    // semaphore again and report all three stages if progress stalls.
    unsigned attempts=0;
    while(xSemaphoreTake(s,pdMS_TO_TICKS(15))!=pdTRUE){
        if(++attempts%10==0)
            ESP_LOGW(tag,"strip wait even=%d odd=%d dma=%d",
                stage[0].load(),stage[1].load(),stage[2].load());
    }
}
void signal(SemaphoreHandle_t s){
    if(xSemaphoreGive(s)!=pdTRUE)ESP_LOGE(tag,"duplicate strip release");
}
void produce(int parity){
    for(int i=parity;i<strips;i+=2){
        Slot& slot=ring[i%activeSlots()];
        stage[parity]=i;
        acquire(slot.empty);
        compose(i,slot.data);
        // Slot zero and slot one were released before either of the last
        // two transfers. The first new submit is fenced by the old drain.
        if(!i)waitLast();
        signal(slot.full);
    }
}
void oddStrips(void*){
    for(;;){if(xSemaphoreTake(launch,portMAX_DELAY)==pdTRUE)produce(1);}
}
void waitLast(){
    if(!inFlight)return;
    acquire(drained);
    inFlight=false;
    delivered.measure(completedUs);
}
void transfer(void*){
    for(;;){
        // The first signal publishes the new frame and its immutable
        // orientation. Do not read frame.q while waiting for that signal.
        while(xSemaphoreTake(ring[0].full,portMAX_DELAY)!=pdTRUE){}
        const int count=activeSlots();
        const int orientation=frame.q;
        const bool track=profiling;
        for(int i=0;i<strips;i++){
            Slot& slot=ring[i%count];
            stage[2]=i;
            // Strip 0 was acquired above. Start DMA immediately and still
            // wait for each later strip before handing it to the bus.
            if(i)acquire(slot.full);
            if(i==strips-1)signal(painted); // no further reads from frame
            auto t=track?esp_timer_get_time():0;
            if(!i && track)stats.first+=t-frameStart;
            board::sendStrip(board::startColumn(i,board::columns),orientation,slot.data);
            if(track)stats.queue+=esp_timer_get_time()-t;
            // The preceding strip can now be reused. The current one
            // stays with DMA until the following submit or the final drain.
            if(i)signal(ring[(i-1)%count].empty);
        }
        auto t=track?esp_timer_get_time():0;
        board::finishDisplay();
        completedUs=esp_timer_get_time();
        if(track)stats.end+=completedUs-t;
        signal(ring[(strips-1)%count].empty);
        signal(drained);
    }
}
void showFrame(int64_t begun,bool overlap){
    if(!frame.menu || frame.sheet.active()){
        prepareLight(frame.solarDay,frame.light);
        prepareView(frame.pose,frame.wind);
        if(frame.opacity)preparePanel(frame.panel);
    }
    if(!sender){
        for(int i=0;i<strips;i++){
            if(frame.q&1)board::finishDisplay();
            Pixel* p=ring[(frame.q&1)?0:i%2].data;
            compose(i,p);
            board::sendStrip(board::startColumn(i,board::columns),frame.q,p);
        }
        board::finishDisplay();
        delivered.started=begun;
        delivered.panel=frame.opacity&&!frame.menu;
        delivered.measure(esp_timer_get_time());
        return;
    }
    if(profiling)frameStart=esp_timer_get_time();
    signal(launch);
    produce(0);
    acquire(painted);
    inFlight=true;
    delivered.started=begun;
    delivered.panel=frame.opacity&&!frame.menu;
    if(!overlap)waitLast();
}
void allocate(){
    for(int i=0;i<slots;i++){
        Slot& slot=ring[i];
        const uint32_t caps=i<transferSlots ? MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA
                                           : MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT;
        slot.data=static_cast<Pixel*>(heap_caps_aligned_alloc(16,bufferBytes,caps));
        if(!slot.data){
            ESP_ERROR_CHECK(i>=2?ESP_OK:ESP_ERR_NO_MEM);
            for(int j=2;j<i;j++){heap_caps_free(ring[j].data);ring[j].data=nullptr;}
            break;
        }
        slot.empty=xSemaphoreCreateBinaryStatic(&slot.a);
        slot.full=xSemaphoreCreateBinaryStatic(&slot.b);
        xSemaphoreGive(slot.empty);
    }
    ESP_LOGI(tag,"SnowFrame Meili 0.58-public PSRAM=%u KiB DMA=%u internal=%u",
        unsigned(esp_psram_get_size()/1024),ring[slots-1].data?unsigned(transferSlots):2u,unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
}
// Local USB console: no network control, no credential input or readback.
void usb(void*){
    fcntl(STDIN_FILENO,F_SETFL,O_NONBLOCK);
    char buf[64];
    static char line[4+768+1];
    bool overflow=false;
    unsigned used=0;
    for(;;){
        int len=read(STDIN_FILENO,buf,sizeof buf);
        for(int i=0;i<len;i++){
            char c=buf[i];
            if(c!='\r'&&c!='\n'){
                if(used<sizeof line-1)line[used++]=c;
                else overflow=true;
                continue;
            }
            if(overflow){used=0;overflow=false;continue;}
            line[used]=0;
            if(used==3&&!memcmp(line,"GGP",3))board::previewPanel();
            if(used==3&&!memcmp(line,"GGH",3))board::previewPanel(false);
            // Fixed local controls. No filesystem path, payload or credentials on serial.
            if(used==4&&!memcmp(line,"GGSK",4))music::requestSeekCheck();
            if(used==4&&!memcmp(line,"GGSL",4))previewSlides.store(true);
            if(used==3&&!memcmp(line,"GGV",3)){
                standby::report();
                // Check the published list without exposing file names or starting audio.
                auto player=music::status();
                music::Entry current{};
                bool matched=music::entry(player.index,player.revision,current) &&
                    !strcmp(current.title,player.title) && !strcmp(current.format,player.format);
                ESP_LOGI(tag,"TF playlist tracks=%d row_ok=%d mode=%d playing=%d",
                         player.count,int(matched),int(player.mode),int(player.state==music::State::Playing));
                auto s=gallery::status();
                int ready=0, checking=0;
                for(int j=0;j<32;++j){
                    const auto state=gallery::availability(j);
                    ready+=state==gallery::Card::Ready;
                    checking+=state==gallery::Card::Checking;
                }
                ESP_LOGI(tag,"gallery status demo=%d far=%d card=%u meili=%d meiliCard=%u namcha=%d namchaCard=%u closeCard=%u everest=%d everestCard=%u scene=%d ready=%d checking=%d",
                    s.demo,s.far,unsigned(s.card),s.meili,unsigned(s.meiliCard),s.namcha,unsigned(s.namchaCard),
                    unsigned(s.closeCard),s.everest,unsigned(s.everestCard),s.scene,ready,checking);
            }
            if(used==4 && (line[3]=='0'||line[3]=='1')){
                if(!memcmp(line,"GGX",3))gallery::setDemo(line[3]=='1');
                if(!memcmp(line,"GGF",3))gallery::select(line[3]=='1');
            }
            if(used==4&&!memcmp(line,"GGF2",4))gallery::selectMeili();
            if(used==4&&!memcmp(line,"GGF4",4))gallery::selectEverest();
            if(used==5&&!memcmp(line,"GGF",3)&&line[3]>='0'&&line[3]<='3'&&line[4]>='0'&&line[4]<='9')
                gallery::selectScene(10*(line[3]-'0')+(line[4]-'0'));
            if(used==3&&!memcmp(line,"GGS",3))sleepCheck.store(true);
            if(used>4&&!memcmp(line,"GGW ",4)){
                bool ok=cacheHangzhou(line+4,used-4);
                ESP_LOGI(tag,"USB Hangzhou cache accepted=%d",ok);
            }
            if(used==3&&!memcmp(line,"GGB",3))runTest.store(1);
            if(used==3&&!memcmp(line,"GGR",3))runTest.store(2);
            if(used==3&&!memcmp(line,"GGC",3))runTest.store(3);
            if(used==3&&!memcmp(line,"GGO",3))runTest.store(4);
            if(used==3&&!memcmp(line,"GGD",3))runTest.store(5);
            // Same trace in a fixed 180-degree orientation for regression
            // checks on a flat bench. Never change the IMU or saved settings.
            if(used==4&&!memcmp(line,"GGD2",4))runTest.store(25);
            if(used==3&&!memcmp(line,"GGQ",3))runTest.store(6);
            if(used==12&&!memcmp(line,"GGF ",4)){
                uint32_t h=0;
                bool valid=true;
                for(int j=4;j<12;j++){
                    char c=line[j];
                    if(c>='0'&&c<='9')h=(h<<4)|(c-'0');
                    else if(c>='A'&&c<='F')h=(h<<4)|(c-'A'+10);
                    else {valid=false;break;}
                }
                if(valid)music::requestLookup(h);
            }
            if(used==14&&!memcmp(line,"GGT ",4)&&!provision::status().synced){
                long long t=0;
                for(int j=4;j<14;j++){
                    if(line[j]<'0'||line[j]>'9'){t=0;break;}
                    t=t*10+line[j]-'0';
                }
                if(t>=1735689600LL&&t<4102444800LL){
                    bool ok=board::setClock(t);
                    ESP_LOGI(tag,"USB time=%lld RTC verified=%d",t,ok);
                }
            }
            used=0;
        }
        // Bound polling on the host. Off the cable no USB command can arrive.
        const int wait=standby::dark.load()?(usb_serial_jtag_is_connected()?100:1000):25;
        vTaskDelay(pdMS_TO_TICKS(wait));
    }
}
// Reproducible IMU stops for the physical display. Use a private filter so
// the actual hand reference continues to update throughout the test.
struct CenterCheck {
    board::RestFit fit;
    Motion motion;
    View view{};
    int tick=0,stage=0;
    int startMs=-1;
    bool report=false;
    View sample(int64_t microseconds,View shown){
        while(tick<=microseconds/10000){
            // 1 s calibration, then a 10 degree tilt, hold and advance to
            // 20 degrees without moving back to the initial hand position.
            float d=std::clamp((tick-110)*.2f,0.f,10.f)+std::clamp((tick-445)*.2f,0.f,10.f);
            float angle=d*.01745329252f;
            float speed=(tick>110&&tick<=160)||(tick>445&&tick<=495)?20.f:0.f;
            const auto before=fit.phase;
            view=fit.feed(motion,{0,cosf(angle),sinf(angle),-speed,0,0},.01f,&shown);
            if(before==board::RestFit::Phase::Follow&&fit.phase==board::RestFit::Phase::Returning){
                startMs=tick*10;
                report=true;
            }
            ++tick;
        }
        return view;
    }
    void record(View shown,int frameStartMs,int sentMs){
        if(report){
            report=false;
            int stop=startMs<4000?1600:4950;
            ESP_LOGI(tag,"return_timing trigger_ms=%d frame_start_ms=%d sent_ms=%d from=%d to=%d",
                startMs-stop,frameStartMs-stop,sentMs-stop,int(fit.from.y*1000),int(shown.y*1000));
        }
        constexpr int when[]={185,289,400,520,624,735};
        if(stage<6 && tick>=when[stage]){
            ESP_LOGI(tag,"return_check step=%d ms=%d shown=%d target=%d",stage,tick*10,int(shown.y*1000),int(view.y*1000));
            ++stage;
        }
    }
};
struct Test {
    int64_t begin=0;
    unsigned mode=0,limited=0;
    bool inverted=false;
    unsigned percentile(unsigned pct)const{
        unsigned n=0;
        for(int ms=0;ms<=100;++ms){
            n+=delivered.gaps[ms];if(n*100>=delivered.count*pct)return ms;
        }
        return 100;
    }
    void step(int64_t t){
        if(begin && t-begin>=8000000){
            waitLast();
            auto us=std::max<int64_t>(t,delivered.last)-begin;
            const auto& count=delivered.count;
            auto sum=delivered.sum;
            auto worst=delivered.worst,over=delivered.over,withPanel=delivered.withPanel;
            ESP_LOGI(tag,"benchmark frames=%u elapsed_ms=%u fps_x100=%u avg_us=%u max_gap_us=%u over40ms=%u",
              count,unsigned(us/1000),unsigned(count*100000000LL/us),unsigned(sum/std::max(1u,count)),worst,over);
            unsigned k=std::max(1u,count);
            ESP_LOGI(tag,"per_frame_us compose=%u,%u swap=%u,%u submit=%u first=%u finish=%u",
                stats.strips[0]/k,stats.strips[1]/k,stats.swap[0]/k,stats.swap[1]/k,stats.queue/k,stats.first/k,stats.end/k);
            ESP_LOGI(tag,"timing mode=%u panel_frames=%u p50_ms=%u p95_ms=%u overlay_us=%u,%u q=%d",
                mode,withPanel,percentile(50),percentile(95),stats.overlay[0]/k,stats.overlay[1]/k,frame.q);
            ESP_LOGI(tag,"test mode=%u limited=%u mean_sweep_us=%u",mode,limited,
                unsigned(sum/k>stats.first/k?(sum-stats.first)/k:0));
            snow::reportCosts(k);
            profiling=false;
            *this={};
        }
        unsigned request=runTest.exchange(0);
        if(request&&!begin){
            waitLast();
            inverted=request==25;
            mode=inverted?5:request;
            ESP_LOGI(tag,"benchmark 8s tilt sweep mode=%u",mode);
            snow::reportCosts(0);
            stats={};profiling=true;
            delivered={};
            begin=delivered.last=esp_timer_get_time();
        }
    }

};
// Renderer owns one 450 KiB RGB565 page. Horizontal slides use row
// order. Vertical slides use contiguous slots owned by strip producers.
// Cache lifetime extends through the last painted barrier.
struct MenuLayer {
    using Page=prefs::Page;
    slide::Motion motion;
    slide::State sheet{};
    Pixel* pixels=nullptr;
    Page cached=Page::None;
    unsigned revision=0;
    int64_t previewStart=0,firstSent=0,previousSent=0;
    int sample=-1,steps=0,holds=0,misses=0,lastShown=-1,frames=0;
    int maxGap=0;
    bool completed=false;
    void release(){
        if(pixels)heap_caps_free(pixels);
        pixels=nullptr;cached=Page::None;
    }
    void sleep(){
        release();motion.reset();sheet={};previewStart=0;sample=-1;
        prefs::blockActions(false);
    }
    // Read-only, USB-triggered display check. Never feeds touches to
    // buttons, changes the selected scene, starts audio or provisions Wi-Fi.
    Page target(int64_t now,bool available,prefs::Drag& drag){
        const Page real=prefs::page();
        drag=prefs::drag();
        if(previewSlides.exchange(false) && available && !previewStart &&
           real==Page::None && sheet.page==Page::None && prefs::canPreview()){
            previewStart=now;
            sample=-1;
            ESP_LOGI(tag,"menu preview begin freePSRAM=%u",scenecard::freePSRAM());
        }
        if(!previewStart)return real;
        const int ms=int((now-previewStart)/1000);
        // Repeat the same four strokes per page: short return, open,
        // abort closing and finally close. No synthetic button events.
        constexpr int window=800;
        if(real!=Page::None || !available || ms>=16*window){
            previewStart=0;sample=-1;
            if(!sheet.active())prefs::blockActions(false);
            ESP_LOGI(tag,"menu preview end freePSRAM=%u",scenecard::freePSRAM());
            return real;
        }
        constexpr Page pages[]={Page::Settings,Page::Music,Page::Demo,Page::Mountains};
        if(sample!=ms/window){
            sample=ms/window;lastShown=-1;
            steps=misses=holds=frames=maxGap=0;completed=false;
            firstSent=previousSent=0;
        }
        Page p=pages[sample/4];
        const bool closing=(sample&2)!=0;
        const int phase=ms%window;
        const int length=(sample&1)?278:132;
        const int distance=phase<360?length*phase/360:length;
        const int shown=closing?Width-distance:distance;
        if(phase<455){
            drag={p,shown};
            return closing?p:Page::None;
        }
        const bool commit=prefs::gesture::commit(p,closing,shown,240,240);
        return closing!=commit?p:Page::None;
    }
    void update(Page page,int64_t now,bool snap,prefs::Drag drag){
        if(snap)motion.reset(page);
        Page surface=drag.page==Page::None?page:drag.page;
        if(surface!=Page::None && !pixels && sheet.page!=surface){
            pixels=static_cast<Pixel*>(heap_caps_aligned_alloc(16,Width*Height*sizeof(Pixel),
                                                     MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
        }
        // On allocation failure retain the committed page and controls.
        if(!pixels){motion.reset(page);drag={};}
        sheet=motion.update(page,now,drag);
        if(sheet.page==Page::None)release();
        if(sheet.active() || previewStart)prefs::blockActions(true);
    }
    bool capture(){
        if(!pixels || sheet.page==Page::None)return false;
        if(sheet.page==cached && (sheet.active() || revision==prefs::revision()))return false;
        cached=sheet.page;
        revision=prefs::revision();
        if(!sheet.horizontal())return true;
        prefs::paint(pixels,0,Width,255,sheet.page);
        return false;
    }
    void presented(prefs::Drag drag){
        if(previewStart && sample>=0 && !completed){
            const auto end=esp_timer_get_time();
            if(drag.page!=Page::None){
                if(drag.page!=sheet.page || sheet.shown!=drag.shown)++misses;
                if(lastShown==sheet.shown)++holds;
                else{
                    if(!firstSent)firstSent=end;
                    if(previousSent)maxGap=std::max(maxGap,int(end-previousSent));
                    previousSent=end;
                    ++frames;
                }
            }else if(sheet.active() && sheet.shown!=lastShown)++steps;
            else if(!sheet.active()){
                const int expected=(sample%4==1 || sample%4==2)?Width:0;
                if(sheet.shown!=expected)++misses;
                ESP_LOGI(tag,"menu slide n=%d end=%d frames=%d span_us=%u max_us=%d holds=%d steps=%d misses=%d freePSRAM=%u",
                    sample,sheet.shown,frames,unsigned(previousSent-firstSent),maxGap,holds,steps,misses,scenecard::freePSRAM());
                completed=true;
            }
            lastShown=sheet.shown;
        }
        if(!sheet.active() && !previewStart)prefs::blockActions(false);
    }
};
void renderer(void*){
    standby::owner.store(xTaskGetCurrentTaskHandle());
    launch=xSemaphoreCreateBinaryStatic(&launchStorage);
    drained=xSemaphoreCreateBinaryStatic(&drainStorage);
    painted=xSemaphoreCreateBinaryStatic(&paintStorage);
    ESP_LOGI(tag,"renderer before workers free=%u largest=%u",unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)),unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)));
    if(ring[slots-1].data){
        if(xTaskCreatePinnedToCore(oddStrips,"odd-strips",5632,nullptr,4,&helper,0)==pdPASS&&
           xTaskCreatePinnedToCore(transfer,"panel-dma",4096,nullptr,7,&sender,1)==pdPASS){
            ESP_LOGI(tag,"two producers, DMA in order");
        }else{
            ESP_LOGW(tag,"renderer single worker fallback");
            if(helper)vTaskDelete(helper);
            helper=sender=nullptr;
            for(int i=2;i<slots;i++){heap_caps_free(ring[i].data);ring[i].data=nullptr;}
        }
    }
    int prevDay=-1,prevLight=-1,mid=-1,nearby=-1,alpha=-1,shown=-1;
    int frames=0,hits=0,skips=0,level=-1;
    int64_t logAt=0,cost=0,due=0;
    int maxPoseX=0,maxPoseY=0;
    int fadeSteps=0,fadeDirection=0;
    View pose{};
    bool ready=false;
    unsigned revision=~0u,weatherRevision=~0u;
    Test test{};
    CenterCheck check{};
    board::rotation::Gravity probe{};
    int probeTick=0;
    bool probing=false,screenOff=false;
    int64_t demoStart=0,prevPresentation=0;
    unsigned gapMax=0,gapCount=0,over50=0;
    unsigned lightMax=0,lightTotal=0;
    // Seed once per boot. RTC sync, gallery changes and the 30 s light demo
    // must never restart the independent valley cloud clock.
    const gallery::CloudClock clouds(esp_random());
    MenuLayer layer;
    for(;;){
        auto t=esp_timer_get_time();
        // Finish sliding the picker away against the old mountain before
        // releasing it. A TF read can take longer than the entire transition.
        const bool holdPicker=layer.sheet.page==prefs::Page::Mountains && !gallery::loading();
        const bool sceneChanged=!holdPicker && gallery::service(t);
        // Both drawing workers have relinquished the previous scene. Keep
        // the last complete display image when loading, not a second model.
        if(gallery::loading()){
            waitLast();
            due=0;
            vTaskDelay(pdMS_TO_TICKS(6));
            continue;
        }
        const auto scene=gallery::status();
        const bool demo=scene.demo;
        if(!demo || sceneChanged || !demoStart){
            demoStart=demo?t:0;prevPresentation=0;
            gapMax=gapCount=over50=lightMax=lightTotal=0;
        }
        prefs::service();
        test.step(t);
        auto in=board::input();
        if(sleepCheck.exchange(false) && !test.begin && in.external && !screenOff)
            board::testPowerKey();
        const bool blank=in.sleeping;
        if(blank!=screenOff){
            waitLast();
            board::presented(-1);
            if(blank)standby::enter();
            else standby::resume();
            board::displaySleep(blank);
            if(blank)layer.sleep();
            screenOff=blank;
            ESP_LOGI(tag,"display sleep=%d battery=%d external=%d",blank,in.battery,in.external);
            pose={};level=prevDay=alpha=-1;due=0;
            t=esp_timer_get_time();
        }
        if(blank){standby::park();continue;}
        auto now=deviceClock();
        auto status=services();
        if(!now.synchronized)status.sync=Sync::Waiting;
        else if(status.sync==Sync::Waiting)status.sync=Sync::Hold;
        const bool weatherChange=status.revision!=weatherRevision ||
            in.battery!=frame.panel.battery || in.external!=frame.panel.external ||
            status.weather.connected!=frame.panel.weather.connected ||
            status.weather.feed!=frame.panel.weather.feed || status.sync!=frame.panel.sync;
        if(ready!=in.ready){ready=in.ready;ESP_LOGI(tag,"IMU calibrated: %d",ready);}
        if(test.begin){
            if(test.inverted)in.q=2;
            in.returning=false;
            in.opacity=(test.mode==5 || test.mode==6)?255:0;
        }
        if(test.mode==3){
            if(t<=test.begin)check={};
            in.pose=check.sample(t-test.begin,pose);
            in.returning=check.fit.phase==board::RestFit::Phase::Returning;
        }else if(test.begin){
            float phase=float(t-test.begin)*.00000157079633f;
            in.pose=(test.mode==2||test.mode==6)?View{sinf(8*phase),sinf(6*phase)}:View{sinf(phase),sinf(phase*1.5f)};
        }
        // USB-only display self-test feeds the real detector. Use no
        // simulated touches, and fence physical input during the sweep.
        const bool leaving=probing&&test.mode!=4;
        probing=test.mode==4;
        if(probing){
            if(t<=test.begin){probe={};probeTick=0;board::presented(-1);}
            // Gravity is sampled on the 100 Hz IMU task, independently of
            // frame delivery. Replay it on the same clock even during startup.
            constexpr float xs[]={0,1,0,-1},ys[]={1,0,-1,0};
            while(probeTick<=(t-test.begin)/10000){
                int index=(probeTick/160)%4;
                probe.update(xs[index],ys[index],0,.01f,true);
                ++probeTick;
            }
            in.q=probe.q;
        }
        const bool turning=in.q!=frame.q || leaving;
        if(turning)pose={};
        prefs::Drag drag;
        const auto requested=layer.target(t,!test.begin && in.external && !in.opacity,drag);
        const bool menu=requested!=prefs::Page::None;
        layer.update(requested,t,turning || alpha<0 || test.begin,drag);
        const bool sliding=layer.sheet.active();
        const bool transition=sliding || frame.sheet.active();
        if(menu)in.opacity=0;
        bool changed=test.begin||fabsf(pose.x-in.pose.x)>=.007f||fabsf(pose.y-in.pose.y)>=.006f;
        // Finish the last fraction of a pixel even inside the noise gate.
        if(in.pose.x==0 && in.pose.y==0 && (pose.x!=0||pose.y!=0))changed=true;
        if(changed){
            pose=board::advance(pose,in.pose,in.returning);
            if(test.begin&&(pose.x!=in.pose.x||pose.y!=in.pose.y))++test.limited;
        }
        maxPoseX=std::max(maxPoseX,int(fabsf(pose.x)*1000));
        maxPoseY=std::max(maxPoseY,int(fabsf(pose.y)*1000));
        int solarDay=now.day,solarSec=now.second;
        snow::siteTime(solarDay,solarSec);
        const int light=gallery::lightTime(solarDay,solarSec,t);
        View camera=pose;
        const float wind=scene.namcha?clouds.seconds(t):sinf(float(t%64000000LL)*(.00000009817477f));
        int fg=0,bg=cloudShift(pose,wind,fg);
        if(scene.namcha)bg=gallery::CloudClock::idleKey(bg,in.external);
        // Automatic brightness follows the same ramp as the overlay.
        // A manual setting still takes precedence in prefs::brightness.
        const int ambient=!now.synchronized?128:(now.second<21600||now.second>=79200?58:140);
        const int baseLevel=ambient+((166-ambient)*in.opacity+127)/255;
        const int pageLevel=(baseLevel*(Width-layer.sheet.shown)+166*layer.sheet.shown+Width/2)/Width;
        int target=prefs::brightness(pageLevel);
        // All poses use the same fully filtered strip renderer. No delayed
        // detail change when the hand stops and no extra settle frame.
        const bool moving=scene.namcha&&!menu&&(turning||changed);
        // Suppress duplicate frames while held. The next touch coordinate
        // can wake the idle loop in 6 ms. Keep live background changes and
        // always submit both the first and the final composited frame.
        const bool advancing=transition && (layer.previewStart || drag.page==prefs::Page::None ||
            !frame.sheet.active() || layer.sheet.shown!=frame.sheet.shown ||
            layer.sheet.page!=frame.sheet.page || changed || prevLight!=light || mid!=bg || nearby!=fg);
        bool draw=advancing||sceneChanged||turning||revision!=prefs::revision()||menu!=frame.menu||level!=target||(!menu&&(
            prevDay!=solarDay||prevLight!=light||changed||in.opacity!=alpha||mid!=bg||nearby!=fg||
            (in.opacity&&(shown!=now.second/60||weatherChange))));
        if(draw){
            const bool opened=!menu && in.opacity && !frame.opacity;
            weatherRevision=status.revision;
            const bool refreshStrips=layer.capture();
            frame={camera,wind,light,in.opacity,{now.day,now.second,status.sync,status.weather,in.battery,in.external},menu,in.q,moving,
                   layer.sheet,layer.pixels,refreshStrips,solarDay};
            revision=prefs::revision();
            if(!test.begin&&!menu)board::rendering(pose);
            if(demo && !menu){
                auto begun=esp_timer_get_time();
                prepareLight(frame.solarDay,frame.light);
                unsigned dur=unsigned(esp_timer_get_time()-begun);
                lightTotal+=dur;lightMax=std::max(lightMax,dur);
            }
            // With steady brightness and orientation the next render may
            // run during the tail of the ordered transfer. Keep transitions
            // and diagnostics which need an exact timestamp synchronous.
            const bool continuous=!transition&&changed&&!sceneChanged&&!menu&&!demo&&!turning&&
                !probing&&test.mode!=3&&level==target;
            showFrame(t,continuous);
            layer.presented(drag);
            if(!probing)board::presented(frame.q);
            if(sceneChanged && !menu)ESP_LOGI(tag,"gallery sent far=%d meili=%d namcha=%d demo=%d scene_sec=%d clock_sec=%d everest=%d scene=%d",
                scene.far,scene.meili,scene.namcha,scene.demo,light,now.second,scene.everest,scene.scene);
            if(opened&&!test.begin)ESP_LOGI(tag,"panel sent clock_valid=%d sync=%d weather=%d battery=%d external=%d provider=%s",
                now.synchronized,int(status.sync),int(status.weather.feed),in.battery,in.external,status.weather.meteo?"Open-Meteo":"Windy");
            if(!test.begin && !frame.menu && alpha>=0 && in.opacity!=alpha){
                const int dir=in.opacity>alpha?1:-1;
                if(dir!=fadeDirection){fadeDirection=dir;fadeSteps=0;}
                if(in.opacity>0&&in.opacity<255)++fadeSteps;
                else if(fadeSteps){
                    ESP_LOGI(tag,"panel fade end=%d intermediate=%d",in.opacity,fadeSteps);
                    fadeDirection=fadeSteps=0;
                }
            }else if(frame.menu||test.begin||alpha<0)fadeDirection=fadeSteps=0;
            if(turning)ESP_LOGI(tag,"rotation sent cw=%d slots=%d probe=%d",90*frame.q,activeSlots(),int(probing));
            if(level!=target){board::brightness(target);level=target;}
            prevDay=solarDay;prevLight=light;mid=bg;nearby=fg;alpha=in.opacity;shown=now.second/60;
            frames++;if(changed)hits++;
            auto end=esp_timer_get_time();
            if(demo && !menu){
                if(prevPresentation){
                    unsigned gap=unsigned(end-prevPresentation);
                    gapMax=std::max(gapMax,gap);over50+=gap>50000;gapCount++;
                }
                prevPresentation=end;
                if(end-demoStart>=3000000){
                    ESP_LOGI(tag,"light frames=%u elapsed_ms=%u maxgap_ms=%u over50=%u prep_us=%u peak_us=%u sec=%d",
                      gapCount,unsigned((end-demoStart)/1000),gapMax/1000,over50,
                      lightTotal/std::max(gapCount,1u),lightMax,light);
                    demoStart=end;gapMax=gapCount=over50=lightMax=lightTotal=0;
                }
            }else prevPresentation=0;
            cost+=end-t;
            if(test.mode==3)check.record(pose,int((t-test.begin)/1000),int((end-test.begin)/1000));
        }else {waitLast();++skips;}
        if(t>=logAt){
            ESP_LOGI(tag,"sent=%d motion=%d idle=%d avg_us=%u internal_min=%u stack_min=%u",
                frames,hits,skips,unsigned(frames?cost/frames:0),
                unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),unsigned(uxTaskGetStackHighWaterMark(nullptr)));
            ESP_LOGI(tag,"IMU ready=%d peak_xy=%d,%d dual=%d helper_stack_min=%u dma_stack_min=%u",
                ready,maxPoseX,maxPoseY,helper!=nullptr,
                helper?unsigned(uxTaskGetStackHighWaterMark(helper)):0u,
                sender?unsigned(uxTaskGetStackHighWaterMark(sender)):0u);
            ESP_LOGI(tag,"station=%d clock_valid=%d sync=%d weather=%d freePSRAM=%u KiB largestPSRAM=%u KiB",
                status.weather.connected,now.synchronized,int(status.sync),int(status.weather.feed),
                scenecard::freePSRAM(),unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)/1024));
            if(gallery::status().demo)ESP_LOGI(tag,"demo tick scene_sec=%d clock_sec=%d far=%d",light,now.second,gallery::status().far);
            maxPoseX=maxPoseY=0;
            logAt=t+6000000;frames=hits=skips=0;cost=0;
        }
        // Absolute deadlines avoid adding a full tick to every frame.
        if(!draw)due=t+6000;
        else {
            // 480 x 480 RGB565 at 40 MHz quad SPI needs at least 23 ms.
            // During a drag use the actual bus budget; other modes keep 30 Hz.
            const int cadence=transition?26000:33333;
            due=(due<t-4500 || due>t+2000 ? t : due)+cadence;
        }
        int delay=int((due-esp_timer_get_time()+500)/1000);
        // A completed DMA drain already let lower priorities run. Avoid
        // an extra tick of drift on frames that used the entire budget.
        if(delay>0 || !sender)vTaskDelay(pdMS_TO_TICKS(delay>1?delay:1));
        else taskYIELD();
    }
}
}
extern "C" void app_main(){
    allocate();
    standby::init();
    ESP_LOGI(tag,"PIE swap self-test=%d",board::rotation::initSwap());
    auto nvs=nvs_flash_init();
    if(nvs!=ESP_OK)ESP_LOGW(tag,"NVS unavailable, kept existing data: %s",esp_err_to_name(nvs));
    gallery::init(nvs==ESP_OK);
    prefs::init(nvs==ESP_OK);
    board::startDevices();
    board::initDisplay();
    // Do not float RESET, chip select, PA shutdown or SD DAT3 during a nap.
    for(const auto pin : {board::touchReset,board::lcdReset,board::cs,GPIO_NUM_46,GPIO_NUM_41})
        gpio_sleep_sel_dis(pin);
    provision::init(nvs==ESP_OK);
    music::init();
    if(xTaskCreatePinnedToCore(usb,"usb-clock",5632,nullptr,2,nullptr,0)!=pdPASS)
        ESP_LOGW(tag,"USB diagnostics unavailable");
    ESP_ERROR_CHECK(xTaskCreatePinnedToCore(renderer,"mountain",10240,nullptr,4,nullptr,1)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
}
