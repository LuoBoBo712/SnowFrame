#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <unistd.h>
#include <fcntl.h>
#include "board.h"
#include "music.h"
#include "gallery.h"
#include "scenecard.h"
#include "follow.h"
#include "sensors.h"
#include "rotation.h"
#include "settings.h"
#include "provision.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_psram.h"
#include "esp_log.h"
#include "nvs_flash.h"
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
};
Frame frame{};
TaskHandle_t helper=nullptr, sender=nullptr;
// Private handshakes cannot consume an unrelated driver notification.
// A new frame may start only after the last panel DMA has relinquished it.
StaticSemaphore_t launchStorage,drainStorage;
SemaphoreHandle_t launch=nullptr,drained=nullptr;
std::atomic<int> stage[3]{};
std::atomic<unsigned> runTest{0};
std::atomic<bool> sleepCheck{false};

struct Profile { unsigned strips[2],swap[2],overlay[2],queue,first,end; } stats;
bool profiling=false;
int64_t frameStart=0;
static_assert(board::rotation::width==Width && Width==Height && slots==6 &&
              board::columns==board::rotation::columns);
int activeSlots(){return (frame.q&1)?4:slots;}
void compose(int i,Pixel* dst){
    // For transposed strips reuse two of the original six DMA allocations
    // as private workspaces. No full-screen buffer or extra heap use.
    Pixel* p=dst;
    if(frame.q&1)p=ring[sender?4+(i&1):1].data;
    int64_t t=profiling?esp_timer_get_time():0;
    const int x=board::startColumn(i,board::columns);
    if(!frame.menu){
        ESP_ERROR_CHECK(renderColumns(p,x,board::columns,frame.pose,frame.wind,true,
            frame.light,frame.panel.day,nullptr,frame.opacity==255)?ESP_OK:ESP_ERR_INVALID_ARG);
        if(profiling){
            auto mark=esp_timer_get_time();
            stats.strips[i&1]+=mark-t;
            t=mark;
        }
        if(frame.opacity)paintPanel(p,x,board::columns,frame.panel,frame.opacity);
    }
    if(frame.menu||(frame.opacity&&x<449&&x+board::columns>393))prefs::paint(p,x,board::columns);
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
        signal(slot.full);
    }
}
void oddStrips(void*){
    for(;;){if(xSemaphoreTake(launch,portMAX_DELAY)==pdTRUE)produce(1);}
}
void transfer(void*){
    for(;;){
        // The first signal publishes the new frame and its immutable
        // orientation. Do not read frame.q while waiting for that signal.
        while(xSemaphoreTake(ring[0].full,portMAX_DELAY)!=pdTRUE){}
        const int count=activeSlots();
        for(int i=0;i<strips;i++){
            Slot& slot=ring[i%count];
            stage[2]=i;
            // The even and odd producers start together. Once both first
            // strips are complete, let the bus run while preparing strip 2.
            if(i==0)acquire(ring[1].full);
            else if(i>=2)acquire(slot.full);
            auto t=profiling?esp_timer_get_time():0;
            if(!i && profiling)stats.first+=t-frameStart;
            board::sendStrip(board::startColumn(i,board::columns),frame.q,slot.data);
            if(profiling)stats.queue+=esp_timer_get_time()-t;
            // The preceding strip can now be reused. The current one
            // stays with DMA until the following submit or the final drain.
            if(i)signal(ring[(i-1)%count].empty);
        }
        auto t=profiling?esp_timer_get_time():0;
        board::finishDisplay();
        if(profiling)stats.end+=esp_timer_get_time()-t;
        signal(ring[(strips-1)%count].empty);
        signal(drained);
    }
}
void showFrame(){
    if(!frame.menu){
        prepareLight(frame.panel.day,frame.light);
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
        return;
    }
    if(profiling)frameStart=esp_timer_get_time();
    signal(launch);
    produce(0);
    acquire(drained);
}
void allocate(){
    for(int i=0;i<slots;i++){
        Slot& slot=ring[i];
        slot.data=static_cast<Pixel*>(heap_caps_aligned_alloc(16,bufferBytes,MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA));
        if(!slot.data){
            ESP_ERROR_CHECK(i>=2?ESP_OK:ESP_ERR_NO_MEM);
            for(int j=2;j<i;j++){heap_caps_free(ring[j].data);ring[j].data=nullptr;}
            break;
        }
        slot.empty=xSemaphoreCreateBinaryStatic(&slot.a);
        slot.full=xSemaphoreCreateBinaryStatic(&slot.b);
        xSemaphoreGive(slot.empty);
    }
    ESP_LOGI(tag,"SnowFrame TF Gallery 0.32 PSRAM=%u KiB DMA=%u internal=%u",
        unsigned(esp_psram_get_size()/1024),ring[slots-1].data?unsigned(slots):2u,unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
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
            // Fixed local controls. No filesystem path, payload or credentials on serial.
            if(used==3&&!memcmp(line,"GGI",3))scenecard::requestInstall();
            if(used==3&&!memcmp(line,"GGJ",3))scenecard::requestMeiliInstall();
            if(used==3&&!memcmp(line,"GGV",3)){
                auto s=gallery::status();
                ESP_LOGI(tag,"gallery status demo=%d far=%d card=%u meili=%d meiliCard=%u",s.demo,s.far,unsigned(s.card),s.meili,unsigned(s.meiliCard));
            }
            if(used==4 && (line[3]=='0'||line[3]=='1')){
                if(!memcmp(line,"GGX",3))gallery::setDemo(line[3]=='1');
                if(!memcmp(line,"GGF",3))gallery::select(line[3]=='1');
            }
            if(used==4&&!memcmp(line,"GGF2",4))gallery::selectMeili();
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
        vTaskDelay(pdMS_TO_TICKS(25));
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
    int64_t begin=0,sum=0,last=0;
    unsigned count=0,worst=0,over=0,mode=0,limited=0;
    unsigned short gaps[101]{};
    unsigned withPanel=0;
    unsigned percentile(unsigned pct)const{
        unsigned n=0;
        for(int ms=0;ms<=100;++ms){
            n+=gaps[ms];if(n*100>=count*pct)return ms;
        }
        return 100;
    }
    void step(int64_t t){
        if(begin && t-begin>=8000000){
            auto us=t-begin;
            ESP_LOGI(tag,"benchmark frames=%u elapsed_ms=%u fps_x100=%u avg_us=%u max_gap_us=%u over40ms=%u",
              count,unsigned(us/1000),unsigned(count*100000000LL/us),unsigned(sum/std::max(1u,count)),worst,over);
            unsigned k=std::max(1u,count);
            ESP_LOGI(tag,"per_frame_us compose=%u,%u swap=%u,%u submit=%u first=%u finish=%u",
                stats.strips[0]/k,stats.strips[1]/k,stats.swap[0]/k,stats.swap[1]/k,stats.queue/k,stats.first/k,stats.end/k);
            ESP_LOGI(tag,"timing mode=%u panel_frames=%u p50_ms=%u p95_ms=%u overlay_us=%u,%u q=%d",
                mode,withPanel,percentile(50),percentile(95),stats.overlay[0]/k,stats.overlay[1]/k,frame.q);
            ESP_LOGI(tag,"test mode=%u limited=%u mean_sweep_us=%u",mode,limited,
                unsigned(sum/k>stats.first/k?(sum-stats.first)/k:0));
            profiling=false;
            *this={};
        }
        unsigned request=runTest.exchange(0);
        if(request&&!begin){
            mode=request;
            ESP_LOGI(tag,"benchmark 8s tilt sweep mode=%u",mode);
            stats={};profiling=true;
            begin=last=esp_timer_get_time();
        }
    }
    void measure(int64_t t,int64_t end){
        if(begin){
            unsigned d=unsigned(end-last);
            ++gaps[std::min(100u,(d+500)/1000)];
            withPanel+=frame.opacity&&!frame.menu;
            sum+=end-t;
            last=end;count++;worst=std::max(worst,d);over+=d>40000;
        }
    }
};
void renderer(void*){
    launch=xSemaphoreCreateBinaryStatic(&launchStorage);
    drained=xSemaphoreCreateBinaryStatic(&drainStorage);
    if(ring[slots-1].data){
        if(xTaskCreatePinnedToCore(oddStrips,"odd-strips",6144,nullptr,4,&helper,0)==pdPASS&&
           xTaskCreatePinnedToCore(transfer,"panel-dma",4096,nullptr,7,&sender,1)==pdPASS){
            ESP_LOGI(tag,"two producers, DMA in order");
        }else{
            if(helper)vTaskDelete(helper);
            helper=sender=nullptr;
            for(int i=2;i<slots;i++){heap_caps_free(ring[i].data);ring[i].data=nullptr;}
        }
    }
    int prevDay=-1,prevLight=-1,mid=-1,nearby=-1,alpha=-1,shown=-1;
    int frames=0,hits=0,skips=0,level=-1;
    int64_t logAt=0,cost=0,due=0;
    int maxPoseX=0,maxPoseY=0;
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
    for(;;){
        auto t=esp_timer_get_time();
        const bool sceneChanged=gallery::service(t);
        const bool demo=gallery::status().demo;
        if(!demo || sceneChanged || !demoStart){
            demoStart=demo?t:0;prevPresentation=0;
            gapMax=gapCount=over50=lightMax=lightTotal=0;
        }
        prefs::service();
        bool menu=prefs::visible();
        test.step(t);
        auto in=board::input();
        if(sleepCheck.exchange(false) && !test.begin && in.external && !screenOff)
            board::testPowerKey();
        const bool blank=in.sleeping;
        if(blank!=screenOff){
            board::presented(-1);
            board::displaySleep(blank);
            screenOff=blank;
            ESP_LOGI(tag,"display sleep=%d battery=%d external=%d",blank,in.battery,in.external);
            pose={};level=prevDay=alpha=-1;due=0;
            t=esp_timer_get_time();
        }
        if(blank){vTaskDelay(pdMS_TO_TICKS(50));continue;}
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
        bool changed=test.begin||fabsf(pose.x-in.pose.x)>=.007f||fabsf(pose.y-in.pose.y)>=.006f;
        // Finish the last fraction of a pixel even inside the noise gate.
        if(in.pose.x==0 && in.pose.y==0 && (pose.x!=0||pose.y!=0))changed=true;
        if(changed){
            pose=board::advance(pose,in.pose,in.returning);
            if(test.begin&&(pose.x!=in.pose.x||pose.y!=in.pose.y))++test.limited;
        }
        maxPoseX=std::max(maxPoseX,int(fabsf(pose.x)*1000));
        maxPoseY=std::max(maxPoseY,int(fabsf(pose.y)*1000));
        const int light=gallery::lightTime(now.day,now.second,t);
        float wind=sinf(float(t%64000000LL)*(.00000009817477f));
        int fg,bg=cloudShift(pose,wind,fg);
        int target=prefs::brightness((menu||in.opacity)?166:(!now.synchronized?128:(now.second<21600||now.second>=79200?58:140)));
        bool draw=sceneChanged||turning||revision!=prefs::revision()||menu!=frame.menu||level!=target||(!menu&&(
            prevDay!=now.day||prevLight!=light||changed||in.opacity!=alpha||mid!=bg||nearby!=fg||
            (in.opacity&&(shown!=now.second/60||weatherChange))));
        if(draw){
            const bool opened=!menu && in.opacity && !frame.opacity;
            weatherRevision=status.revision;
            frame={pose,wind,light,in.opacity,{now.day,now.second,status.sync,status.weather,in.battery,in.external},menu,in.q};
            revision=prefs::revision();
            if(!test.begin&&!menu)board::rendering(pose);
            if(demo && !menu){
                auto begun=esp_timer_get_time();
                prepareLight(frame.panel.day,frame.light);
                unsigned dur=unsigned(esp_timer_get_time()-begun);
                lightTotal+=dur;lightMax=std::max(lightMax,dur);
            }
            showFrame();
            if(!probing)board::presented(frame.q);
            if(sceneChanged && !menu)ESP_LOGI(tag,"gallery sent far=%d meili=%d demo=%d scene_sec=%d clock_sec=%d",
                gallery::status().far,gallery::status().meili,gallery::status().demo,light,now.second);
            if(opened&&!test.begin)ESP_LOGI(tag,"panel sent clock_valid=%d sync=%d weather=%d battery=%d external=%d provider=%s",
                now.synchronized,int(status.sync),int(status.weather.feed),in.battery,in.external,status.weather.meteo?"Open-Meteo":"Windy");
            if(turning)ESP_LOGI(tag,"rotation sent cw=%d slots=%d probe=%d",90*frame.q,activeSlots(),int(probing));
            if(level!=target){board::brightness(target);level=target;}
            prevDay=now.day;prevLight=light;mid=bg;nearby=fg;alpha=in.opacity;shown=now.second/60;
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
            test.measure(t,end);
            if(test.mode==3)check.record(pose,int((t-test.begin)/1000),int((end-test.begin)/1000));
        }else skips++;
        if(t>=logAt){
            ESP_LOGI(tag,"sent=%d motion=%d idle=%d avg_us=%u internal_min=%u stack_min=%u",
                frames,hits,skips,unsigned(frames?cost/frames:0),
                unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),unsigned(uxTaskGetStackHighWaterMark(nullptr)));
            ESP_LOGI(tag,"IMU ready=%d peak_xy=%d,%d dual=%d helper_stack_min=%u dma_stack_min=%u",
                ready,maxPoseX,maxPoseY,helper!=nullptr,
                helper?unsigned(uxTaskGetStackHighWaterMark(helper)):0u,
                sender?unsigned(uxTaskGetStackHighWaterMark(sender)):0u);
            ESP_LOGI(tag,"station=%d clock_valid=%d sync=%d weather=%d",
                status.weather.connected,now.synchronized,int(status.sync),int(status.weather.feed));
            if(gallery::status().demo)ESP_LOGI(tag,"demo tick scene_sec=%d clock_sec=%d far=%d",light,now.second,gallery::status().far);
            maxPoseX=maxPoseY=0;
            logAt=t+6000000;frames=hits=skips=0;cost=0;
        }
        // Absolute deadlines avoid adding a full tick to every frame.
        if(!draw)due=t+6000;
        else due=(due<t-4500 || due>t+2000 ? t : due)+33333;
        int delay=int((due-esp_timer_get_time()+500)/1000);
        vTaskDelay(pdMS_TO_TICKS(delay>1?delay:1));
    }
}
}
extern "C" void app_main(){
    allocate();
    ESP_LOGI(tag,"PIE swap self-test=%d",board::rotation::initSwap());
    auto nvs=nvs_flash_init();
    if(nvs!=ESP_OK)ESP_LOGW(tag,"NVS unavailable, kept existing data: %s",esp_err_to_name(nvs));
    gallery::init(nvs==ESP_OK);
    prefs::init(nvs==ESP_OK);
    board::startDevices();
    board::initDisplay();
    provision::init(nvs==ESP_OK);
    music::init();
    if(xTaskCreatePinnedToCore(usb,"usb-clock",6144,nullptr,2,nullptr,0)!=pdPASS)
        ESP_LOGW(tag,"USB diagnostics unavailable");
    ESP_ERROR_CHECK(xTaskCreatePinnedToCore(renderer,"mountain",11264,nullptr,4,nullptr,1)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
}
