#pragma once
#include <stdint.h>
#include "driver/gpio.h"
#include "device_clock.h"
#include "network.h"
namespace board {
constexpr gpio_num_t sck=GPIO_NUM_38,cs=GPIO_NUM_12,lcdReset=GPIO_NUM_39;
constexpr gpio_num_t d0=GPIO_NUM_4,d1=GPIO_NUM_5,d2=GPIO_NUM_6,d3=GPIO_NUM_7;
constexpr gpio_num_t sda=GPIO_NUM_15,scl=GPIO_NUM_14,touchIrq=GPIO_NUM_11,touchReset=GPIO_NUM_40;
constexpr int columns=20;
constexpr int stripPixels=columns*snow::Height;
static_assert(snow::Width==480 && snow::Height==480 && snow::Width%columns==0);
struct Input {snow::View pose;int opacity;bool ready;int q;bool returning;int battery=-1;bool external=false,sleeping=false;};
void startDevices();
// Task context only, after startDevices(). True if UTC also verified on the RTC.
bool setClock(long long epoch);
Input input();
void presented(int q);
void previewPanel(bool show=true);
void testPowerKey();
void rendering(snow::View pose);
void initDisplay();
void displaySleep(bool asleep);
void brightness(uint8_t level);
void sendStrip(int x,int q,snow::Pixel* data);
void finishDisplay();
}
