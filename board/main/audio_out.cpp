/*
 * SPDX-FileCopyrightText: 2015-2022 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: Apache-2.0
 *
 * ES8311 clock and DAC settings adapted from Waveshare's 07_ES8311
 * example (es8311.c). Modified for IDF 5.5, shared I2C and TX-only I2S.
 * No microphone, demonstration samples, startup tone, or playback task.
 */
#include "audio_out.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>

namespace audio_out {
namespace {
constexpr auto pa=GPIO_NUM_46;   // NS4150B PA_CTRL is active high.
constexpr uint8_t address=0x18;
constexpr int transferMs=25;
i2c_master_bus_handle_t bus=nullptr;
i2c_master_dev_handle_t codec=nullptr;
i2s_chan_handle_t tx=nullptr;
bool configured=false,clocking=false,enabled=false;
int requested=0;

bool put(uint8_t reg,uint8_t value){
    const uint8_t msg[]={reg,value};
    return codec && i2c_master_transmit(codec,msg,sizeof msg,transferMs)==ESP_OK;
}
bool get(uint8_t reg,uint8_t& value){
    return codec && i2c_master_transmit_receive(codec,&reg,1,&value,1,transferMs)==ESP_OK;
}
bool update(uint8_t reg,uint8_t mask,uint8_t bits){
    uint8_t old;
    return get(reg,old) && put(reg,uint8_t((old & ~mask) | bits));
}
bool silence(){
    enabled=false;
    // Mute the external amplifier even if the codec or I2C bus failed.
    bool off=gpio_set_level(pa,0)==ESP_OK;
    bool muted=update(0x31,0x60,0x60);
    return put(0x32,0) && muted && off;
}
int bound(int percent){return percent<=0?0:percent>100?100:percent;}
bool gain(){
    if(!requested)return silence();
    // 0xBF is unity in 0.5 dB steps. Leave 3 dB of headroom even at 100%.
    int level=185+int(60.f*log10f(float(requested)*.01f)-.5f);
    if(!put(0x32,uint8_t(level)))return false;
    if(enabled)return true;
    if(!update(0x31,0x60,0) || gpio_set_level(pa,1)!=ESP_OK)return false;
    enabled=true;
    return true;
}
bool initCodec(){
    if(!codec){
        if(i2c_master_probe(bus,address,transferMs)!=ESP_OK)return false;
        i2c_device_config_t cfg{};
        cfg.dev_addr_length=I2C_ADDR_BIT_LEN_7;
        cfg.device_address=address;
        cfg.scl_speed_hz=400000;
        if(i2c_master_bus_add_device(bus,&cfg,&codec)!=ESP_OK)return false;
    }
    // At 256 x Fs the vendor's coefficient table has the same divider
    // fields for every supported rate. Keep the ADC and mic at reset.
    if(!put(0x00,0x1f)||!put(0x00,0x00)||!put(0x00,0x80)||!silence())return false;
    if(!put(0x01,0x3f)||!update(0x02,0xf8,0)||!put(0x03,0x10)||
       !put(0x04,0x10)||!put(0x05,0)||!update(0x06,0x3f,0x03)||
       !update(0x07,0x3f,0)||!put(0x08,0xff))return false;
    if(!put(0x09,0x0c)||!put(0x0d,0x01)||!put(0x12,0)||
       !put(0x13,0x10)||!put(0x37,0x08))return false;
    uint8_t fmt,mute;
    return get(0x09,fmt) && (fmt&0x1f)==0x0c &&
           get(0x31,mute) && (mute&0x60)==0x60;
}
bool initTx(int rate){
    i2s_chan_config_t channel=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO,I2S_ROLE_MASTER);
    channel.dma_desc_num=5;
    channel.dma_frame_num=192;
    channel.auto_clear_after_cb=true;  // Underrun must not replay stale PCM.
    if(i2s_new_channel(&channel,&tx,nullptr)!=ESP_OK)return false;
    i2s_std_config_t cfg{};
    cfg.clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(uint32_t(rate));
    cfg.slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,I2S_SLOT_MODE_STEREO);
    cfg.gpio_cfg.mclk=GPIO_NUM_42;
    cfg.gpio_cfg.bclk=GPIO_NUM_9;
    cfg.gpio_cfg.ws=GPIO_NUM_45;
    cfg.gpio_cfg.dout=GPIO_NUM_8;
    cfg.gpio_cfg.din=I2S_GPIO_UNUSED;
    if(i2s_channel_init_std_mode(tx,&cfg)!=ESP_OK || i2s_channel_enable(tx)!=ESP_OK)return false;
    clocking=true;
    return true;
}
}

void init(i2c_master_bus_handle_t shared){
    // Preload the LOW latch before making PA_CTRL an output. No codec
    // transaction, pin clock, or audio channel is started at boot.
    if(gpio_set_level(pa,0)!=ESP_OK || gpio_set_direction(pa,GPIO_MODE_OUTPUT)!=ESP_OK)return;
    bus=shared;
}
bool start(int rate,int percent){
    stop();
    if(!bus || tx)return false;
    switch(rate){
        case 8000:case 11025:case 12000:case 16000:case 22050:
        case 24000:case 32000:case 44100:case 48000:break;
        default:return false;
    }
    if(gpio_set_level(pa,0)!=ESP_OK || !initTx(rate) || !initCodec()){
        stop();return false;
    }
    vTaskDelay(pdMS_TO_TICKS(15));
    requested=bound(percent);
    configured=true;
    return true;
}
bool write(const int16_t* stereo,size_t frames){
    if(!configured)return false;
    if(!frames)return true;
    if(!stereo || frames>SIZE_MAX/4){stop();return false;}
    // The panel has a single speaker. Preserve both channels, including
    // recordings panned entirely to the right. Never mutate decoder data.
    int16_t mixed[2*192];
    while(frames){
        size_t n=frames>192?192:frames;
        for(size_t i=0;i<n;i++){
            int32_t v=int32_t(stereo[2*i])+stereo[2*i+1];
            mixed[2*i]=mixed[2*i+1]=int16_t(v/2);
        }
        size_t sent=0;
        if(i2s_channel_write(tx,mixed,n*4,&sent,125)!=ESP_OK || sent!=n*4){
            stop();return false;
        }
        // Only a successful PCM write can open the analog signal path.
        if(!enabled && requested && !gain()){stop();return false;}
        frames-=n;
        stereo+=2*n;
    }
    return true;
}
void volume(int percent){
    if(!configured)return;
    requested=bound(percent);
    if(enabled && !gain())stop();
}
void stop(){
    configured=false;
    requested=0;
    if(bus)gpio_set_level(pa,0);
    enabled=false;
    if(codec && clocking){
        silence();
        put(0x00,0x1f); // hold the codec in reset before dropping MCLK
    }
    if(tx){
        if(clocking && i2s_channel_disable(tx)!=ESP_OK)return;
        clocking=false;
        if(i2s_del_channel(tx)==ESP_OK)tx=nullptr;
    }
}
}
