#include "standby.h"
#include "board.h"
#include "power.h"
#include "music.h"
#include "audio_out.h"
#include "sensors.h"
#include "rotation.h"
#include <atomic>
#include "settings.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include <sys/time.h>
namespace board {
namespace {
constexpr char tag[]="sensors";
i2c_master_bus_handle_t bus;
i2c_master_dev_handle_t imu,rtc,tp,pmu;
StaticSemaphore_t rtcGateStorage;
SemaphoreHandle_t rtcGate=nullptr;
portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
Input latest{};
snow::View displayPose{};
std::atomic<int> onScreen{0};
std::atomic<int> preview{0};
std::atomic<bool> testToggle{false};
std::atomic<bool> pending{false}, levelWake{false}, masked{false};
std::atomic<TaskHandle_t> motionOwner{nullptr};
void IRAM_ATTR onTouch(void*){
    pending.store(true);
    if(!levelWake.load())return;
    // A level interrupt must be masked until the CST9220 report is acknowledged.
    gpio_intr_disable(touchIrq);
    masked.store(true);
    BaseType_t wake=pdFALSE;
    if(auto t=motionOwner.load())vTaskNotifyGiveFromISR(t,&wake);
    if(wake)portYIELD_FROM_ISR();
}
void touchWake(bool enable){
    if(!tp)return;
    gpio_intr_disable(touchIrq);
    levelWake.store(false);
    masked.store(false);
    if(enable && esp_sleep_enable_gpio_wakeup()==ESP_OK &&
       gpio_wakeup_enable(touchIrq,GPIO_INTR_LOW_LEVEL)==ESP_OK){
        levelWake.store(true);
    }else{
        gpio_wakeup_disable(touchIrq);
        gpio_set_intr_type(touchIrq,GPIO_INTR_NEGEDGE);
    }
    gpio_intr_enable(touchIrq);
    if(!gpio_get_level(touchIrq))pending.store(true);
}
bool attach(uint8_t address,i2c_master_dev_handle_t& device){
    if(i2c_master_probe(bus,address,30)!=ESP_OK)return false;
    i2c_device_config_t cfg{};
    cfg.dev_addr_length=I2C_ADDR_BIT_LEN_7;cfg.device_address=address;cfg.scl_speed_hz=400000;
    return i2c_master_bus_add_device(bus,&cfg,&device)==ESP_OK;
}
bool readReg(i2c_master_dev_handle_t dev,uint8_t reg,uint8_t* buf,int n){
    return i2c_master_transmit_receive(dev,&reg,1,buf,n,15)==ESP_OK;
}
bool writeReg(i2c_master_dev_handle_t dev,uint8_t reg,uint8_t v){
    const uint8_t b[]={reg,v};
    return i2c_master_transmit(dev,b,2,20)==ESP_OK;
}
bool enableBits(uint8_t addr,uint8_t bits){
    uint8_t value=0;
    if(!readReg(pmu,addr,&value,1) || value==0xff)return false;
    if((value&bits)!=bits && !writeReg(pmu,addr,value|bits))return false;
    return readReg(pmu,addr,&value,1) && value!=0xff && (value&bits)==bits;
}
static bool keyReady=false;
static PowerKey key;
static bool setField(uint8_t addr,uint8_t mask,uint8_t bits,uint8_t& result){
    uint8_t v=0;
    if(!readReg(pmu,addr,&v,1) || v==0xff)return false;
    const uint8_t next=(v&~mask)|(bits&mask);
    if(next!=v && !writeReg(pmu,addr,next))return false;
    return readReg(pmu,addr,&result,1) && result==next;
}
void initPower(){
    // Waveshare Key1 is wired to AXP2101 PWRON. Neither GPIO18 nor
    // BOOT is configured here. Keep the original ONLEVEL and OFFLEVEL.
    uint8_t id=0;
    if(!attach(0x34,pmu)||!readReg(pmu,3,&id,1)||id!=0x4a){
        pmu=nullptr;
        ESP_LOGW(tag,"AXP2101 unavailable id=%02x, battery policy disabled",id);
        return;
    }
    bool gauge=enableBits(0x68,1)&&enableBits(0x18,8)&&enableBits(0x30,1);
    uint8_t levels=0,off=0;
    const bool timing=setField(0x27,0x30,PowerKey::level(0),levels);
    const bool backup=setField(0x22,3,PowerKey::offMode(0),off);
    // All eight bits of IRQ enable register 41h are implemented. When
    // VBUS and battery interrupts are enabled, FF is the expected value.
    // Verify the full readback, plus the chip ID in a separate transfer.
    uint8_t before=0,enabled=0;
    if(readReg(pmu,0x41,&before,1)){
        const uint8_t target=before|PowerKey::mask;
        keyReady=(target==before || writeReg(pmu,0x41,target)) &&
            readReg(pmu,0x41,&enabled,1) && enabled==target &&
            readReg(pmu,3,&id,1) && id==0x4a && writeReg(pmu,0x49,PowerKey::mask);
    }
    ESP_LOGI(tag,"PWRON IRQ mask was=%02x now=%02x",before,enabled);
    ESP_LOGI(tag,"AXP2101 id=%02x gauge=%d PWRON=%d long_2s=%d hw_off=%d levels=%02x GPIO18/BOOT untouched",
        id,gauge,keyReady,timing,backup,levels);
}
KeyAction pollKey(uint32_t now){
    uint8_t irq=0;
    if(!keyReady || !readReg(pmu,0x49,&irq,1) || irq==0xff)return KeyAction::None;
    irq&=PowerKey::mask;
    if(irq && !writeReg(pmu,0x49,irq))return KeyAction::None;
    return key.accept(irq,now);
}
void keyPowerOff(){
    // A physical long press is an explicit shutdown, independent of USB
    // or SOC. A failed command leaves the physical OFFLEVEL as fallback.
    ESP_LOGI(tag,"PWRON long press, stopping audio before shutdown");
    music::post(music::Command::Stop);
    vTaskDelay(pdMS_TO_TICKS(120));
    uint8_t ctrl=0;
    if(readReg(pmu,0x10,&ctrl,1) && !(ctrl&3) && writeReg(pmu,0x10,ctrl|1))
        vTaskDelay(pdMS_TO_TICKS(350));
    ESP_LOGW(tag,"PWRON shutdown not completed, hardware hold still available");
}
Supply powerSample(){
    uint8_t status[2]={},soc=0xff,voltage[2]={},gauge=0;
    if(!pmu || !readReg(pmu,0,status,2))return {};
    if((status[0]&8) && readReg(pmu,0x18,&gauge,1) && gauge!=255 && (gauge&8)
        && readReg(pmu,0x34,voltage,2) && readReg(pmu,0xa4,&soc,1)){
        return readSupply(status[0],status[1],soc,((voltage[0]&63)<<8)|voltage[1]);
    }
    return readSupply(status[0],status[1],-1,0);
}
void protectBattery(){
    if(!powerSample().critical())return;
    music::post(music::Command::Stop);
    vTaskDelay(pdMS_TO_TICKS(120));
    uint8_t ctrl=0,status[2]={};
    // Final checks are deliberately adjacent to the irreversible command.
    if(!powerSample().critical() || !readReg(pmu,0x10,&ctrl,1) || (ctrl&3)
       || !readReg(pmu,0,status,2) || (status[0]&0x28)!=8 || (status[1]&0x60)!=0x40)return;
    ESP_LOGW(tag,"power protection: confirmed discharge below 5 percent");
    if(!writeReg(pmu,0x10,ctrl|1))ESP_LOGW(tag,"power off request failed");
}
bool initMotion(){
    uint8_t id=0;
    if(!readReg(imu,0,&id,1)||id!=5)return false;
    // Increment register pointer, ±4 g / ±512 dps. Six-axis ODR ~112 Hz.
    return writeReg(imu,8,0)&&writeReg(imu,2,0x40)&&writeReg(imu,3,0x16)&&
           writeReg(imu,4,0x56)&&writeReg(imu,6,0x11)&&writeReg(imu,8,3);
}
bool sample(snow::Sample& a){
    uint8_t bytes[12];
    if(!readReg(imu,0x35,bytes,12))return false;
    auto word=[&](int i){return int16_t(bytes[i]|(bytes[i+1]<<8));};
    a={word(0)/8192.f,word(2)/8192.f,word(4)/8192.f,
       word(6)/64.f,word(8)/64.f,word(10)/64.f};
    return true;
}
long long readUtc(){
    uint8_t cfg,b[7];
    if(!rtc || !readReg(rtc,0,&cfg,1)||(cfg&0xa2)||!readReg(rtc,4,b,7))return -1;
    return decodeRtc(b);
}
bool restore(){
    auto utc=readUtc();
    if(utc<0)return false;
    timeval t{};t.tv_sec=utc;
    return settimeofday(&t,nullptr)==0;
}
bool saveUtc(){
    time_t now=time(nullptr);tm t{};
    if(!gmtime_r(&now,&t)||t.tm_year<120||t.tm_year>199)return false;
    uint8_t cfg=0;
    if(!readReg(rtc,0,&cfg,1)||(cfg&0x80))return false;
    if((cfg&0x22)&&!writeReg(rtc,0,cfg&~0x22))return false;
    uint8_t v[]={4,uint8_t(bcd(t.tm_sec)),uint8_t(bcd(t.tm_min)),uint8_t(bcd(t.tm_hour)),
        uint8_t(bcd(t.tm_mday)),uint8_t(t.tm_wday),uint8_t(bcd(t.tm_mon+1)),uint8_t(bcd(t.tm_year-100))};
    return i2c_master_transmit(rtc,v,sizeof v,20)==ESP_OK;
}
void sampleTask(void*){
    motionOwner.store(xTaskGetCurrentTaskHandle());
    snow::Motion motion;snow::Touch touch;RestFit fit;
    snow::Sample raw{};
    int64_t prev=0,saveAfter=0,warm=esp_timer_get_time()+250000,logAfter=warm+1200000;
    int errors=0,failed=0;
    Input state{};
    Supply supply{};
    PowerPolicy policy;
    int64_t pollAfter=0,keyAfter=0,powerLog=0,allowOff=esp_timer_get_time()+12000000;
    bool resumeMotion=false;
    int64_t testWake=0,acceptTouch=0;
    PowerKey diagnostic;
    rotation::Gravity gravity;
    int64_t ignoreUntil=0,checkRelease=0;
    bool releaseNeeded=false;
    TickType_t tick=xTaskGetTickCount();
    for(;;){
        int64_t us=esp_timer_get_time();
        unsigned ms=unsigned(us/1000);
        const bool wasAsleep=policy.asleep;
        KeyAction action=KeyAction::None;
        if(pmu && us>=keyAfter){
            action=pollKey(ms);
            keyAfter=us+(wasAsleep?25000:50000);
            if(action!=KeyAction::None || key.armed)testWake=0;
            if(action==KeyAction::Held){
                ESP_LOGI(tag,"PWRON long press, waiting for release");
                music::post(music::Command::Stop);
            }else if(action==KeyAction::Off){
                keyPowerOff();
                tick=xTaskGetTickCount();
                prev=0;
            }
        }
        if(pmu && us>=pollAfter){
            const auto p=powerSample();
            if(!pollAfter || p.external!=supply.external || p.valid!=supply.valid ||
               p.percent!=supply.percent || us>=powerLog){
                ESP_LOGI(tag,"power valid=%d external=%d present=%d discharge=%d battery=%d sleeping=%d",
                    p.valid,p.external,p.present,p.discharge,p.percent,wasAsleep);
                powerLog=us+60000000;
            }

            supply=p;
            pollAfter=us+1000000;
            if(us>=allowOff && policy.observe(p,ms)){
                protectBattery();
                policy.lowSamples=0;
                allowOff=us+5000000;
                tick=xTaskGetTickCount();
            }
        }
        float interval=0;
        if(!wasAsleep&&imu&&sample(raw)){
            float dt=prev?float(us-prev)*1e-6f:.01f;
            prev=us;errors=0;
            if(us>=warm){
                if(resumeMotion){fit.turnTo(motion,gravity.q,raw);resumeMotion=false;}
                interval=dt;
                if(!motion.ready())fit.mount.turn=gravity.q;
                portENTER_CRITICAL(&lock);
                const auto shown=displayPose;
                portEXIT_CRITICAL(&lock);
                state.pose=fit.feed(motion,raw,dt,&shown);
                if(!state.ready && motion.ready())logAfter=us;
                state.ready=motion.ready();
            }
        }else if(!wasAsleep&&imu){
            ++failed;
            if(++errors>=10){
                errors=0;state={};fit.reset();motion.reset();prev=0;
            }
        }
        if(!wasAsleep&&imu&&us>=logAfter){
            ESP_LOGI(tag,"IMU ready=%d n=%d mount=%d fail=%d acc_mg=%d,%d,%d gyro_mdps=%d,%d,%d",
                state.ready,fit.n,fit.mount.turn,failed,int(raw.ax*1000),int(raw.ay*1000),int(raw.az*1000),
                int(raw.gx*1000),int(raw.gy*1000),int(raw.gz*1000));
            ESP_LOGI(tag,"bias_mdps=%d,%d,%d pose_permille=%d,%d stack_min=%u",
                int(fit.mean.gx*1000),int(fit.mean.gy*1000),int(fit.mean.gz*1000),
                int(state.pose.x*1000),int(state.pose.y*1000),unsigned(uxTaskGetStackHighWaterMark(nullptr)));
            logAfter=us+6000000;failed=0;
        }
        bool valid=false,active=false,multiple=false;
        int x=0,y=0;
        if(tp&&(pending||gpio_get_level(touchIrq)==0||prefs::poll(ms)||(releaseNeeded&&us>=checkRelease))){
            pending=false;
            uint8_t cmd[]={0xd0,0x00,0xab},b[15]={};
            bool ok=i2c_master_transmit_receive(tp,cmd,2,b,sizeof b,15)==ESP_OK;
            if(ok)i2c_master_transmit(tp,cmd,3,15);
            valid=ok&&b[6]==0xab;
            if(valid){
                active=point(b,x,y);
                multiple=(b[5]&127)>1;
            }
        }
        if(wasAsleep && masked.load() && gpio_get_level(touchIrq)){
            masked.store(false);
            gpio_intr_enable(touchIrq);
        }
        const bool finger=valid&&(active||multiple);
        float gx=raw.gx-fit.mean.gx,gy=raw.gy-fit.mean.gy,gz=raw.gz-fit.mean.gz;
        const bool moving=interval>0 && state.ready && fit.phase==RestFit::Phase::Follow
                          && (gx*gx+gy*gy+gz*gz)>16.f;
        // Only these two short events can be simulated over USB. Never
        // feed a simulated event to the physical power-off handler.
        const bool request=testToggle.exchange(false);
        const bool wakeTouch=wasAsleep && finger && !releaseNeeded && us>=acceptTouch;
        if(wakeTouch || !supply.external || (!wasAsleep && testWake))testWake=0;
        if(request && !wasAsleep && supply.external && !key.armed &&
           action==KeyAction::None && !finger && !prefs::touching()){
            action=diagnostic.accept(PowerKey::down|PowerKey::shortPress|PowerKey::up,ms);
            testWake=us+2000000;
            ESP_LOGI(tag,"PWRON test short sleep");
        }else if(testWake && us>=testWake && wasAsleep && action==KeyAction::None){
            action=diagnostic.accept(PowerKey::down|PowerKey::shortPress|PowerKey::up,ms);
            testWake=0;
            ESP_LOGI(tag,"PWRON test short wake");
        }
        const bool pressed=action==KeyAction::Toggle;
        policy.update(supply,ms,moving||prefs::touching()||finger||key.armed,
                      wakeTouch || action==KeyAction::Off,pressed);
        if(key.held)policy.asleep=true;
        if(wasAsleep && valid && releaseNeeded){
            releaseNeeded=finger;checkRelease=us+40000;
        }
        if(wasAsleep || policy.asleep){
            valid=active=multiple=false;
            if(wasAsleep!=policy.asleep){
                const bool oldContact=finger||prefs::touching();
                prefs::cancelTouch();
                touch=snow::Touch{};state.pose={};prev=0;
                gravity.cancel();gravity.valid=false;
                touchWake(policy.asleep);
                if(policy.asleep){
                    releaseNeeded=oldContact;checkRelease=us+40000;acceptTouch=us+220000;
                    if(imu)writeReg(imu,8,0);
                }else{
                    if(imu)writeReg(imu,8,3);
                    resumeMotion=true;warm=us+65000;
                    releaseNeeded=finger;checkRelease=us+40000;ignoreUntil=us+200000;
                }
                ESP_LOGI(tag,"power sleeping=%d PWRON=%d touch=%d external=%d",
                    policy.asleep,pressed,finger,supply.external);
            }
        }
        // The image, logical gesture coordinates and IMU axes move as one.
        // Hold the orientation throughout a touch, including release debounce.
        const bool switching=onScreen.load()!=gravity.q;
        if(switching||us<ignoreUntil||releaseNeeded){
            if(valid){
                releaseNeeded=active||multiple;
                checkRelease=us+40000;
                if(releaseNeeded)ignoreUntil=us+150000;
            }
            valid=active=multiple=false;
        }
        const bool clear=!switching && !releaseNeeded && us>=ignoreUntil &&
                         !active && !multiple && !prefs::touching() && !pending;
        if(gravity.update(raw.ax,raw.ay,raw.az,interval,clear)){
            fit.turnTo(motion,gravity.q,raw);
            state.pose={};
            ignoreUntil=us+150000;
            ESP_LOGI(tag,"gravity image_cw=%d",90*gravity.q);
        }
        if(active)rotation::touch(x,y,gravity.q);
        touch.settle(ms);
        prefs::clockShown(touch.showing(ms)&&touch.alpha(ms)>0);
        prefs::sample(ms,valid,active,multiple,x,y);
        auto gesture=prefs::action();
        if(gesture==prefs::Action::Open){
            touch=snow::Touch{};
            ESP_LOGI(tag,"touch settings open");
        }else if(gesture==prefs::Action::Center){
            motion.reset();fit.reset();state={};prev=0;
            ESP_LOGI(tag,"touch long press: IMU recenter");
        }else if(gesture==prefs::Action::Tap){
            touch.toggle(ms);
            ESP_LOGI(tag,"touch panel %s",touch.showing(ms)?"opening":"closing");
        }
        // The two USB preview commands share the normal tap timeline.
        const int show=preview.exchange(0);
        if(show && !policy.asleep && gesture==prefs::Action::None && prefs::canPreview()
           && ((show>0)!=touch.showing(ms)))touch.toggle(ms);
        state.q=gravity.q;
        state.battery=supply.percent;
        state.external=supply.external;
        state.sleeping=policy.asleep;
        state.returning=fit.phase==RestFit::Phase::Returning;
        state.opacity=touch.alpha(ms);
        portENTER_CRITICAL(&lock);latest=state;portEXIT_CRITICAL(&lock);
        if(wasAsleep!=policy.asleep)standby::notify();
        if(rtc&&us>=saveAfter){
            auto s=snow::services();
            if(s.sync==snow::Sync::Online && xSemaphoreTake(rtcGate,0)==pdTRUE){
                bool ok=saveUtc();
                xSemaphoreGive(rtcGate);
                saveAfter=us+(ok?21600LL:60LL)*1000000;
                ESP_LOGI(tag,"RTC write %s",ok?"ok":"failed");
            }else saveAfter=us+2000000;
        }
        if(policy.asleep){
            // PWRON is latched at the PMIC, not a spare ESP GPIO. Timer
            // fallback keeps it responsive and checks the gauge every second.
            unsigned wait=key.armed || releaseNeeded || masked.load() || !levelWake.load()?40:150;
            const auto remaining=pollAfter-esp_timer_get_time();
            if(pmu && remaining<int64_t(wait)*1000)wait=remaining<=1000?1:unsigned(remaining/1000);
            ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(wait));
            tick=xTaskGetTickCount();
        }else{
            if(wasAsleep)tick=xTaskGetTickCount();
            vTaskDelayUntil(&tick,pdMS_TO_TICKS(10));
        }
    }
}
}
void testPowerKey(){testToggle.store(true);}
void previewPanel(bool show){preview.store(show?1:-1);}
void rendering(snow::View pose){
    portENTER_CRITICAL(&lock);displayPose=pose;portEXIT_CRITICAL(&lock);
}
void presented(int q){onScreen.store(q);}
Input input(){
    portENTER_CRITICAL(&lock);auto copy=latest;portEXIT_CRITICAL(&lock);
    return copy;
}
bool setClock(long long epoch){
    if(epoch<1577836800LL || epoch>=4102444800LL || !rtcGate)return false;
    // Serialize multi-transaction RTC updates with the SNTP persistence task.
    // I2C transactions themselves are serialized by the IDF master driver.
    if(xSemaphoreTake(rtcGate,pdMS_TO_TICKS(120))!=pdTRUE)return false;
    timeval t{};t.tv_sec=epoch;
    bool ok=settimeofday(&t,nullptr)==0;
    if(ok && rtc && saveUtc()){
        const long long check=readUtc();
        ok=check>=epoch-1 && check<=epoch+1;
    }else ok=false;
    xSemaphoreGive(rtcGate);
    return ok;
}
void startDevices(){
    rtcGate=xSemaphoreCreateMutexStatic(&rtcGateStorage);
    ESP_ERROR_CHECK(rtcGate?ESP_OK:ESP_ERR_NO_MEM);
    gpio_set_direction(touchReset,GPIO_MODE_OUTPUT);gpio_set_level(touchReset,0);
    vTaskDelay(pdMS_TO_TICKS(12));gpio_set_level(touchReset,1);
    vTaskDelay(pdMS_TO_TICKS(150));
    i2c_master_bus_config_t cfg{};
    cfg.i2c_port=I2C_NUM_0;cfg.sda_io_num=sda;cfg.scl_io_num=scl;
    cfg.clk_source=I2C_CLK_SRC_DEFAULT;cfg.glitch_ignore_cnt=7;cfg.flags.enable_internal_pullup=true;
    ESP_ERROR_CHECK(i2c_new_master_bus(&cfg,&bus));
    initPower();
    audio_out::init(bus);
    if(attach(0x51,rtc))ESP_LOGI(tag,"RTC: %s",restore()?"UTC restored":"awaiting SNTP");
    if(!(attach(0x6b,imu)||attach(0x6a,imu))||!initMotion())imu=nullptr;
    if(attach(0x5a,tp)){
        gpio_config_t c{};c.pin_bit_mask=1ULL<<touchIrq;c.mode=GPIO_MODE_INPUT;
        c.pull_up_en=GPIO_PULLUP_ENABLE;c.intr_type=GPIO_INTR_NEGEDGE;
        ESP_ERROR_CHECK(gpio_config(&c));
        auto err=gpio_install_isr_service(0);
        if(err==ESP_OK||err==ESP_ERR_INVALID_STATE)ESP_ERROR_CHECK(gpio_isr_handler_add(touchIrq,onTouch,nullptr));
    }
    ESP_LOGI(tag,"QMI8658=%d CST9220=%d PCF85063=%d AXP2101=%d",!!imu,!!tp,!!rtc,!!pmu);
    ESP_ERROR_CHECK(xTaskCreatePinnedToCore(sampleTask,"motion",7168,nullptr,6,nullptr,0)==pdPASS?ESP_OK:ESP_ERR_NO_MEM);
}
}
