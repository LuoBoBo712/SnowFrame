#include "board.h"
#include "rotation.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/spi_master.h"
#include <cstring>
namespace board {
namespace {
// CO5300: one-line opcode, three one-line address bytes, and either
// standard register parameters or a four-line RGB565 payload.
spi_device_handle_t io=nullptr;
// Reserve exactly two strip submissions. The SPI result queue is
// drained in submission order before recycling a transaction or DMA slot.
constexpr unsigned depth=8;
spi_transaction_t tx[depth]{};
unsigned head=0,pending=0;
void submit(int reg,const void* data=nullptr,int bytes=0,bool quad=false){
    ESP_ERROR_CHECK(pending<depth?ESP_OK:ESP_ERR_INVALID_STATE);
    auto& t=tx[(head+pending)%depth];
    t={};
    t.cmd=quad?0x32:0x02;
    t.addr=uint32_t(reg)<<8;
    t.length=bytes*8;
    if(quad){
        t.flags=SPI_TRANS_MODE_QIO;
        t.tx_buffer=data;
    }else if(bytes){
        ESP_ERROR_CHECK(bytes<=4?ESP_OK:ESP_ERR_INVALID_SIZE);
        t.flags=SPI_TRANS_USE_TXDATA;
        memcpy(t.tx_data,data,bytes);
    }
    ESP_ERROR_CHECK(spi_device_queue_trans(io,&t,pdMS_TO_TICKS(200)));
    ++pending;
}
void command(int reg,const void* data=nullptr,int n=0){
    submit(reg,data,n);
    finishDisplay();
}
void byteCmd(int reg,uint8_t v){command(reg,&v,1);}
void axis(int reg,int first,int last){
    uint8_t p[]={uint8_t(first>>8),uint8_t(first),uint8_t(last>>8),uint8_t(last)};
    submit(reg,p,4);
}
}
static void collect(unsigned count){
    // The driver's result queue is the sole ownership boundary. A callback
    // from inside the ISR does not guarantee that SPI released the bus yet.
    for(unsigned i=0;i<count;i++){
        spi_transaction_t* t=nullptr;
        ESP_ERROR_CHECK(spi_device_get_trans_result(io,&t,pdMS_TO_TICKS(250)));
        ESP_ERROR_CHECK(t==tx+head?ESP_OK:ESP_ERR_INVALID_STATE);
        head=(head+1)%depth;
        --pending;
    }
}
void finishDisplay(){collect(pending);}
void brightness(uint8_t level){finishDisplay();byteCmd(0x51,level);}
void initDisplay(){
    spi_bus_config_t bus{};
    bus.sclk_io_num=sck;bus.data0_io_num=d0;bus.data1_io_num=d1;
    bus.data2_io_num=d2;bus.data3_io_num=d3;
    bus.data4_io_num=bus.data5_io_num=bus.data6_io_num=bus.data7_io_num=-1;
    bus.flags=SPICOMMON_BUSFLAG_MASTER|SPICOMMON_BUSFLAG_QUAD;
    bus.isr_cpu_id=ESP_INTR_CPU_AFFINITY_1;
    bus.max_transfer_sz=stripPixels*2;
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST,&bus,SPI_DMA_CH_AUTO));
    spi_device_interface_config_t c{};
    c.spics_io_num=cs;
    c.mode=0;
    c.clock_speed_hz=40000000;
    c.command_bits=8;
    c.address_bits=24;
    c.flags=SPI_DEVICE_HALFDUPLEX;
    c.queue_size=depth;
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST,&c,&io));
    ESP_ERROR_CHECK(gpio_set_direction(lcdReset,GPIO_MODE_OUTPUT));
    gpio_set_level(lcdReset,1);vTaskDelay(pdMS_TO_TICKS(15));
    gpio_set_level(lcdReset,0);vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(lcdReset,1);vTaskDelay(pdMS_TO_TICKS(130));
    displaySleep(false);
}
void displaySleep(bool asleep){
    finishDisplay();
    if(asleep){
        byteCmd(0x51,0);command(0x28);
        vTaskDelay(pdMS_TO_TICKS(20));
        command(0x10);
        vTaskDelay(pdMS_TO_TICKS(125));
        return;
    }
    // CO5300 init and native orientation from Waveshare's 2.16" examples.
    command(0x11);vTaskDelay(pdMS_TO_TICKS(125));
    byteCmd(0xfe,0);byteCmd(0xc4,0x80);byteCmd(0x3a,0x55);
    byteCmd(0x53,0x20);byteCmd(0x63,0xff);byteCmd(0x51,0);
    byteCmd(0x58,0);byteCmd(0x36,0xa0);command(0x29);
    vTaskDelay(pdMS_TO_TICKS(20));
}
void sendStrip(int x,int q,snow::Pixel *pixels){
    unsigned previous=pending;
    const auto w=rotation::window(x,q);
    axis(0x2a,w.x,w.x+w.w-1);
    axis(0x2b,w.y,w.y+w.h-1);
    submit(0x2c);
    submit(0x3c,pixels,stripPixels*2,true);
    // Give the peripheral its next address window before collecting
    // the previous results. On return the earlier strip is safe to reuse.
    collect(previous);
}
}
