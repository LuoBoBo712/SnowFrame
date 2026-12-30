#pragma once
#include <atomic>
#include <stdint.h>
#include "esp_pm.h"
#include "esp_sleep.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "provision.h"
#if !CONFIG_PM_ENABLE || !CONFIG_FREERTOS_USE_TICKLESS_IDLE || !CONFIG_USJ_NO_AUTO_LS_ON_CONNECTION || !CONFIG_PM_LIGHT_SLEEP_CALLBACKS
#error The SnowFrame sleep profile requires PM, tickless idle, sleep callbacks and the USB connection guard.
#endif
namespace standby {
// Use the scheduler's light sleep only. It honours driver PM locks and the
// earliest RTOS timer. No manual sleep call is safe during a transfer.
inline esp_pm_lock_handle_t foreground=nullptr, media=nullptr;
inline bool enabled=false;
inline std::atomic<bool> dark{false}, idle{false}, audioBusy{false};
inline std::atomic<unsigned> sleptMs{0}, periods{0}, lastMs{0}, lastSleep{0}, lastPeriods{0};
inline std::atomic<TaskHandle_t> owner{nullptr};
inline int64_t since=0;
inline unsigned startSleep=0,startPeriods=0;
esp_err_t slept(int64_t us, void*);
inline void init(){
    esp_pm_config_t cfg{};
    cfg.max_freq_mhz=240;
    cfg.min_freq_mhz=40;
    cfg.light_sleep_enable=true;
    esp_pm_sleep_cbs_register_config_t callbacks{};
    callbacks.exit_cb=slept;
    // Fail closed at the normal performance level if setup is unavailable.
    if(esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX,0,"screen",&foreground)!=ESP_OK ||
       esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX,0,"media",&media)!=ESP_OK ||
       esp_pm_lock_acquire(foreground)!=ESP_OK || esp_pm_configure(&cfg)!=ESP_OK){
        ESP_LOGW("gongga","standby PM unavailable");return;
    }
    enabled=true;
    const bool telemetry=esp_pm_light_sleep_register_cbs(&callbacks)==ESP_OK;
    ESP_LOGI("gongga","standby configured cpu=240 idle=40 tickless=1 usb_guard=1 stats=%d",int(telemetry));
}
inline void notify(){
    if(auto task=owner.load())xTaskNotifyGive(task);
}
// Called exclusively by the sole owner of all SD and audio I/O. Keep the
// lock across track changes, including preparation before output is enabled.
inline void mediaBusy(bool busy){
    if(!enabled || busy==audioBusy.load())return;
    if(busy)esp_pm_lock_acquire(media);
    else esp_pm_lock_release(media);
    audioBusy.store(busy);
}
inline void report(){
    ESP_LOGI("gongga","standby dark=%d idle=%d radio=%d media=%d usb=%d last_ms=%u light_ms=%u periods=%u",
        int(dark.load()),int(idle.load()),int(provision::standbyReady()),int(audioBusy.load()),
        int(usb_serial_jtag_is_connected()),lastMs.load(),lastSleep.load(),lastPeriods.load());
}
// Only the renderer changes the display lock, after all strips have drained.
inline void enter(){
    since=esp_timer_get_time();
    startSleep=sleptMs.load();startPeriods=periods.load();
    dark.store(true);
    provision::setStandby(true);
}
inline void park(){
    if(enabled && !idle.load() && provision::standbyReady()){
        if(esp_pm_lock_release(foreground)==ESP_OK){
            idle.store(true);
            report();
        }
    }
    ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(idle.load()?600:80));
}
inline void resume(){
    if(idle.exchange(false))esp_pm_lock_acquire(foreground);
    dark.store(false);
    lastMs.store(unsigned((esp_timer_get_time()-since)/1000));
    lastSleep.store(sleptMs.load()-startSleep);
    lastPeriods.store(periods.load()-startPeriods);
    report();
    provision::setStandby(false);
}
}
