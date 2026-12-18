#include "music.h"
#include "scenecard.h"
#include "audio_out.h"
#include "m4a.h"
#include "esp_aac_dec.h"
#include "dr_libs/dr_mp3.h"
#include "dr_libs/dr_wav.h"
#include "dr_libs/dr_flac.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <strings.h>
#include <dirent.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_vfs_fat.h"
#include "esp_log.h"
#include "driver/sdmmc_host.h"
#include "driver/gpio.h"
#include "sdmmc_cmd.h"
#include "esp_timer.h"
namespace music {
namespace {
constexpr char tag[]="gongga", root[]="/tf";
constexpr unsigned block=1152;
constexpr int capacity=96;
enum class Kind {None,Mp3,Wav,Flac,Aac,M4a};
Kind kind(const char* name){
    const char* ext=strrchr(name,'.');
    if(!ext)return Kind::None;
    if(!strcasecmp(ext,".mp3"))return Kind::Mp3;
    if(!strcasecmp(ext,".wav"))return Kind::Wav;
    if(!strcasecmp(ext,".flac"))return Kind::Flac;
    if(!strcasecmp(ext,".m4a")||!strcasecmp(ext,".mp4"))return Kind::M4a;
    if(!strcasecmp(ext,".aac")||!strcasecmp(ext,".adts"))return Kind::Aac;
    return Kind::None;
}
struct Track { char path[768]; };
// M4A stores bare AAC access units. An .aac stream normally carries
// a seven- or nine-byte ADTS header on each unit. Both paths are bounded.
struct Aac {
    FILE* file;
    m4a::Reader mp4;
    void* handle;
    bool container;
    unsigned sampleRate, channelCount;
    uint64_t frames;
    alignas(16) uint8_t packet[8192+16];
    void close(){
        if(handle)esp_aac_dec_close(handle);
        handle=nullptr;
        mp4.close();
        if(file)fclose(file);
        file=nullptr;
    }
    size_t adts(){
        if(fread(packet,1,7,file)!=7||packet[0]!=0xff||(packet[1]&0xf6)!=0xf0)return 0;
        unsigned size=((packet[3]&3)<<11)|(packet[4]<<3)|(packet[5]>>5);
        if(size<=unsigned((packet[1]&1)?7:9))return 0;
        if(fread(packet+7,1,size-7,file)!=size-7)return 0;
        return size;
    }
    bool open(const char* path){
        file=fopen(path,"rb");
        if(!file)return false;
        uint8_t h[10];
        if(fread(h,1,sizeof h,file)!=sizeof h||fseek(file,0,SEEK_SET))return false;
        frames=0;
        container=memcmp(h+4,"ftyp",4)==0||memcmp(h+4,"moov",4)==0||
                  (kind(path)==Kind::M4a&&h[0]!=0xff&&memcmp(h,"ID3",3)!=0);
        if(container){
            if(!mp4.open(file)){ESP_LOGW(tag,"TF M4A unsupported track table");return false;}
            sampleRate=mp4.rate;channelCount=mp4.channels;
            frames=mp4.frames;
        }else{
            long skip=0;
            if(!memcmp(h,"ID3",3)){
                for(int i=6;i<10;i++){
                    if(h[i]&0x80)return false;
                    skip=skip*128+h[i];
                }
                skip+=10+((h[3]==4&&(h[5]&16))?10:0);
            }
            if(fseek(file,skip,SEEK_SET))return false;
            auto size=adts();
            if(!size)return false;
            constexpr unsigned rates[]={96000,88200,64000,48000,44100,32000,24000,
                                       22050,16000,12000,11025,8000,7350,0,0,0};
            sampleRate=rates[(packet[2]>>2)&15];
            channelCount=((packet[2]&1)<<2)|(packet[3]>>6);
            // Estimate ADTS duration from a short group to avoid a full scan.
            unsigned count=1;
            while(count<24&&adts())++count;
            long end=ftell(file);
            if(end>skip&&!fseek(file,0,SEEK_END)){
                long bytes=ftell(file);
                if(bytes>=end)frames=uint64_t(bytes-skip)*1024*count/(end-skip);
            }
            if(fseek(file,skip,SEEK_SET))return false;
        }
        if(channelCount<1||channelCount>2||sampleRate<8000||sampleRate>48000)return false;
        esp_aac_dec_cfg_t cfg{};
        cfg.sample_rate=sampleRate;
        cfg.channel=channelCount;
        cfg.bits_per_sample=16;
        cfg.no_adts_header=container;
        cfg.aac_plus_enable=false;
        auto e=esp_aac_dec_open(&cfg,sizeof cfg,&handle);
        if(e!=ESP_AUDIO_ERR_OK){ESP_LOGW(tag,"TF AAC init err=%d",int(e));return false;}
        return true;
    }
    unsigned read(int16_t* pcm,size_t capacityBytes){
        for(int i=0;i<3;i++){
            size_t n=container?mp4.read(packet,8192):adts();
            if(!n)return 0;
            memset(packet+n,0,16);
            esp_audio_dec_in_raw_t in{};
            in.buffer=packet;
            in.len=n;
            esp_audio_dec_out_frame_t out{};
            out.buffer=reinterpret_cast<uint8_t*>(pcm);
            out.len=capacityBytes;
            esp_audio_dec_info_t info{};
            auto e=esp_aac_dec_decode(handle,&in,&out,&info);
            if(e!=ESP_AUDIO_ERR_OK){
                ESP_LOGW(tag,"TF AAC packet err=%d bytes=%u need=%u",int(e),unsigned(n),unsigned(out.needed_size));
                return 0;
            }
            if(!out.decoded_size)continue;
            if(info.bits_per_sample!=16||info.channel!=channelCount||info.sample_rate!=sampleRate||
               out.decoded_size>capacityBytes||out.decoded_size%(2*channelCount)){
                ESP_LOGW(tag,"TF AAC output mismatch %u Hz %u ch %u bits",unsigned(info.sample_rate),
                         unsigned(info.channel),unsigned(info.bits_per_sample));
                return 0;
            }
            return out.decoded_size/(channelCount*2);
        }
        return 0;
    }
};
struct Decoder {
    Aac aac;
    Kind format;
    drmp3 mp3;
    drwav wav;
    drflac* flac;
    unsigned channels,rate;
    uint64_t length;
    alignas(16) int16_t pcm[2048*2];
    void close(){
        if(format==Kind::Mp3)drmp3_uninit(&mp3);
        if(format==Kind::Wav)drwav_uninit(&wav);
        if(format==Kind::Flac)drflac_close(flac);
        if(format==Kind::Aac||format==Kind::M4a)aac.close();
        format=Kind::None;
        flac=nullptr;
    }
    bool open(const char* path){
        close();
        Kind type=kind(path);
        if(type==Kind::Mp3){
            if(!drmp3_init_file(&mp3,path,nullptr))return false;
            rate=mp3.sampleRate;channels=mp3.channels;
            length=mp3.totalPCMFrameCount;
            if(length==DRMP3_UINT64_MAX)length=0;
            else if(length>uint64_t(mp3.delayInPCMFrames)+mp3.paddingInPCMFrames)
                length-=mp3.delayInPCMFrames+mp3.paddingInPCMFrames;
        }else if(type==Kind::Wav){
            if(!drwav_init_file(&wav,path,nullptr))return false;
            rate=wav.sampleRate;channels=wav.channels;length=wav.totalPCMFrameCount;
        }else if(type==Kind::Flac){
            flac=drflac_open_file(path,nullptr);
            if(!flac)return false;
            rate=flac->sampleRate;channels=flac->channels;length=flac->totalPCMFrameCount;
        }else if(type==Kind::Aac||type==Kind::M4a){
            if(!aac.open(path)){aac.close();return false;}
            rate=aac.sampleRate;channels=aac.channelCount;length=aac.frames;
        }else return false;
        format=type;
        if((channels!=1&&channels!=2)||rate<8000||rate>48000){close();return false;}
        return true;
    }
    unsigned read(){
        unsigned n=0;
        if(format==Kind::Mp3)n=unsigned(drmp3_read_pcm_frames_s16(&mp3,block,pcm));
        if(format==Kind::Wav)n=unsigned(drwav_read_pcm_frames_s16(&wav,block,pcm));
        if(format==Kind::Flac)n=unsigned(drflac_read_pcm_frames_s16(flac,block,pcm));
        if(format==Kind::Aac||format==Kind::M4a)n=aac.read(pcm,sizeof pcm);
        if(channels==1)for(int i=int(n)-1;i>=0;i--)pcm[2*i]=pcm[2*i+1]=pcm[i];
        return n;
    }
    int seconds()const{
        if(length && rate)return int(std::min<uint64_t>((length+rate/2)/rate,86400));
        if(format==Kind::Mp3 && mp3.streamLength>mp3.streamStartOffset && mp3.streamLength<UINT32_MAX){
            const auto* h=mp3.decoder.header;
            const int high[]={0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0};
            const int low[]={0,8,16,24,32,40,48,56,64,80,96,112,128,144,160,0};
            int kbps=((h[1]&24)==24?high:low)[h[2]>>4];
            if(kbps)return int((mp3.streamLength-mp3.streamStartOffset)/(125*kbps));
        }
        return 0;
    }
};
struct Event {Command cmd;int value;unsigned session;};
StaticQueue_t qStorage;
uint8_t entries[12*sizeof(Event)];
QueueHandle_t q=nullptr;
std::atomic<unsigned> generation{0};
std::atomic<bool> terminate{false};
std::atomic<int> newVolume{-1};
Status view{},state{};
portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
Track* tracks=nullptr;
Decoder* decoder=nullptr;
sdmmc_card_t* card=nullptr;
bool output=false;
uint64_t position=0;
unsigned buffered=0;
void publish(){
    portENTER_CRITICAL(&lock);
    view=state;
    portEXIT_CRITICAL(&lock);
}
void change(State next){state.state=next;publish();}
void shutdown(){
    if(output)audio_out::stop();
    output=false;
}
void halt(){
    shutdown();
    decoder->close();
    position=buffered=0;
    state.elapsed=0;
    if(state.state==State::Playing||state.state==State::Paused)change(State::Ready);
}
void enumerate(const char* path,int depth){
    if(depth>3||state.count>=capacity)return;
    DIR* dir=opendir(path);
    if(!dir)return;
    char name[sizeof(Track::path)];
    while(state.count<capacity){
        auto* file=readdir(dir);
        if(!file)break;
        if(file->d_name[0]=='.'||!strcasecmp(file->d_name,"System Volume Information")||
           !strcasecmp(file->d_name,"$RECYCLE.BIN"))continue;
        int k=snprintf(name,sizeof name,"%s/%s",path,file->d_name);
        if(k<0||k>=int(sizeof name))continue;
        if(file->d_type==DT_DIR)enumerate(name,depth+1);
        else if(kind(name)!=Kind::None)memcpy(tracks[state.count++].path,name,k+1);
    }
    closedir(dir);
}
void setTitle(const char* path){
    const char* file=strrchr(path,'/');
    file=file?file+1:path;
    size_t n=std::min<size_t>(strrchr(file,'.')-file,sizeof(state.title)-1);
    while(n && (static_cast<unsigned char>(file[n])&0xc0)==0x80)--n;
    memcpy(state.title,file,n);
    state.title[n]=0;
    Kind k=kind(path);
    strcpy(state.format,k==Kind::Mp3?"MP3":k==Kind::Wav?"WAV":k==Kind::Aac?"AAC":k==Kind::M4a?"M4A":"FLAC");
}
void choose(int index){
    halt();state.index=index;
    const char* file=tracks[index].path;
    setTitle(file);state.duration=0;
    change(State::Scanning);
    // Metadata and a single block are decoded in RAM only. This path does
    // not own an I2S device or call the power-amplifier control functions.
    bool ok=decoder->open(file);
    unsigned frames=ok?decoder->read():0;
    if(frames)state.duration=decoder->seconds();
    ESP_LOGI(tag,"TF %s check frames=%u rate=%u ch=%u seconds=%d output=off stack=%u",
        state.format,frames,ok?decoder->rate:0,ok?decoder->channels:0,state.duration,
        unsigned(uxTaskGetStackHighWaterMark(nullptr)));
    decoder->close();
    memset(decoder->pcm,0,sizeof decoder->pcm);
    change(frames?State::Ready:State::Error);
}
void scan(){
    halt();
    int vol=state.volume;
    state={};state.volume=vol;publish();
    if(card){esp_vfs_fat_sdcard_unmount(root,card);card=nullptr;}
    sdmmc_host_t host=SDMMC_HOST_DEFAULT();
    host.flags=SDMMC_HOST_FLAG_1BIT;
    host.max_freq_khz=SDMMC_FREQ_DEFAULT;
    sdmmc_slot_config_t slot=SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width=1;slot.clk=GPIO_NUM_2;slot.cmd=GPIO_NUM_1;slot.d0=GPIO_NUM_3;
    slot.flags|=SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    // Keep DAT3 high when the card powers up to enter native SD mode.
    gpio_set_pull_mode(GPIO_NUM_41,GPIO_PULLUP_ONLY);
    esp_vfs_fat_mount_config_t cfg{};
    cfg.format_if_mount_failed=false;
    cfg.max_files=7;
    cfg.allocation_unit_size=16384;
    auto err=esp_vfs_fat_sdmmc_mount(root,&host,&slot,&cfg,&card);
    if(err!=ESP_OK){
        card=nullptr;
        ESP_LOGW(tag,"TF mount=%s unchanged",esp_err_to_name(err));
        scenecard::scanned(false);
        change(State::NoCard);return;
    }
    scenecard::scanned(true);
    enumerate(root,0);
    ESP_LOGI(tag,"TF mounted tracks=%d audio output disabled",state.count);
    if(!state.count){change(State::Empty);return;}
    std::sort(tracks,tracks+state.count,[](const Track& a,const Track& b){
        return strcasecmp(a.path,b.path)<0;
    });
    // A .m4a extension does not identify the audio codec. Filter AV3A
    // using the sample entry, so a compatible copy can coexist with it.
    unsigned skipped=0;
    int keep=0;
    for(int i=0;i<state.count;i++){
        auto file=tracks[i].path;
        if(kind(file)==Kind::M4a){
            if(FILE* fp=fopen(file,"rb")){
                auto& reader=decoder->aac.mp4;
                bool vivid=!reader.open(fp)&&reader.objectType==0x101;
                reader.close();
                fclose(fp);
                if(vivid){++skipped;continue;}
            }
        }
        if(keep!=i)tracks[keep]=tracks[i];
        ++keep;
    }
    state.count=keep;
    ESP_LOGI(tag,"TF playlist tracks=%d skipped_AV3A=%u",keep,skipped);
    if(!keep){
        strcpy(state.format,"AV3A");
        change(State::Error);
        return;
    }
    choose(0);
}
void handle(Event e){
    if(e.session!=generation.load())return;
    if(e.cmd==Command::Rescan){scan();return;}
    if(!state.count)return;
    if(e.cmd==Command::Previous||e.cmd==Command::Next){
        choose((state.index+state.count+(e.cmd==Command::Next?1:-1))%state.count);
        return;
    }
    if(e.cmd!=Command::PlayPause)return;
    if(e.value==0){
        if(state.state==State::Playing){shutdown();change(State::Paused);}
        return;
    }
    if(e.value!=1||(state.state!=State::Ready&&state.state!=State::Paused))return;
    if(state.state==State::Ready && !decoder->open(tracks[state.index].path)){
        change(State::Error);return;
    }
    buffered=decoder->read();
    if(terminate.load()||e.session!=generation.load()){halt();return;}
    if(!buffered||!audio_out::start(decoder->rate,state.volume)){
        decoder->close();audio_out::stop();change(State::Error);return;
    }
    output=true;
    change(State::Playing);
}
#include "music_lookup.inc"
void worker(void*){
    tracks=static_cast<Track*>(heap_caps_calloc(capacity,sizeof(Track),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    decoder=static_cast<Decoder*>(heap_caps_aligned_calloc(16,1,sizeof(Decoder),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!decoder||!tracks){scenecard::scanned(false);change(State::Error);vTaskDelete(nullptr);return;}
    vTaskDelay(pdMS_TO_TICKS(550));
    scan();
    for(;;){
        if(terminate.exchange(false))halt();
        scenecard::service(card!=nullptr,output||state.state==State::Paused);
        const int vol=newVolume.exchange(-1);
        if(vol>=0){
            state.volume=vol;
            if(output)audio_out::volume(vol);
            publish();
        }
        Event event{};
        if(xQueueReceive(q,&event,output?0:pdMS_TO_TICKS(45))==pdTRUE){
            handle(event);continue;
        }
        if(!output && state.state!=State::Paused && !terminate.load() && queryPending.exchange(false))runLookup();
        if(!output||terminate.load())continue;
        unsigned frames=buffered?buffered:decoder->read();
        buffered=0;
        if(!frames){halt();continue;} // never advance to an unattended song
        if(terminate.load())continue;
        if(!audio_out::write(decoder->pcm,frames)){halt();change(State::Error);continue;}
        position+=frames;
        int elapsed=int(position/decoder->rate);
        if(elapsed!=state.elapsed){
            state.elapsed=elapsed;
            publish();
        }
    }
}
}
void requestLookup(uint32_t hash){
    queryHash.store(hash);
    queryPending.store(true);
}
Status status(){
    portENTER_CRITICAL(&lock);
    Status s=view;
    portEXIT_CRITICAL(&lock);
    return s;
}
void init(){
    q=xQueueCreateStatic(12,sizeof(Event),entries,&qStorage);
    if(!q||xTaskCreatePinnedToCore(worker,"music",20480,nullptr,3,nullptr,0)!=pdPASS){
        q=nullptr;scenecard::scanned(false);change(State::Error);
    }
}
void post(Command cmd,int value){
    if(!q)return;
    if(cmd==Command::Stop){
        generation.fetch_add(1);terminate=true;
    }else if(cmd==Command::Volume){
        newVolume=std::clamp(value,0,100);
    }else{
        Event e{cmd,value,generation.load()};
        xQueueSend(q,&e,0);
    }
}
}
