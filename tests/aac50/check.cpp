#include "m4a.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <strings.h>
#include <vector>

// The stub records the input for verification. No PCM is emitted.
#define ESP_LOGW(...)
constexpr int ESP_AUDIO_ERR_OK=0;
using Packet=std::vector<uint8_t>;
Packet submitted;
struct esp_aac_dec_cfg_t {unsigned sample_rate,channel,bits_per_sample;bool no_adts_header,aac_plus_enable;} cfg;
struct esp_audio_dec_in_raw_t {uint8_t* buffer;size_t len;};
struct esp_audio_dec_out_frame_t {uint8_t* buffer;size_t len,decoded_size;};
struct esp_audio_dec_info_t {unsigned sample_rate,channel,bits_per_sample;};
int esp_aac_dec_open(esp_aac_dec_cfg_t* c,unsigned,void** h){cfg=*c;*h=&cfg;return 0;}
void esp_aac_dec_close(void*){}
bool failReset=false;
unsigned resets=0;
int esp_aac_dec_reset(void* h){assert(h==&cfg);++resets;submitted.clear();return failReset;}
int esp_aac_dec_decode(void*,esp_audio_dec_in_raw_t* in,esp_audio_dec_out_frame_t* out,esp_audio_dec_info_t* info){
    submitted.assign(in->buffer,in->buffer+in->len);
    *info={cfg.sample_rate,cfg.channel,16};
    out->decoded_size=1024*cfg.channel*2;
    assert(out->decoded_size<=out->len);
    return 0;
}
int untilCancel=0;
bool seekCancelled(){return untilCancel>0 && !--untilCancel;}
#include "decoder.inc"

int16_t pcm[2048*2];
void checkFile(const char* file,bool exact){
    Aac a{};
    assert(a.open(file));
    std::vector<Packet> units;
    std::vector<long> offsets;
    for(;;){
        const long start=ftell(a.file);
        if(!a.read(pcm,sizeof pcm))break;
        units.push_back(submitted);
        offsets.push_back(start);
    }
    assert(units.size()>=32);
    if(exact)assert(a.frames==units.size()*1024);
    unsigned checks=0;
    auto jump=[&](uint64_t t){
        uint64_t goal=t;
        const auto lastResets=resets;
        assert(a.seek(goal,pcm) && resets==lastResets+1);
        assert(goal==t/1024*1024);
        size_t n=goal/1024;
        if(!a.container){
            auto it=std::find(offsets.begin(),offsets.end(),ftell(a.file));
            assert(it!=offsets.end());
            if(exact)assert(n==size_t(it-offsets.begin()));
            n=it-offsets.begin();
        }
        if(n)assert(submitted==units[n-1]); // pre-roll
        else assert(submitted.empty());
        assert(a.read(pcm,sizeof pcm)==1024 && submitted==units[n]);
        ++checks;
    };
    jump(a.frames-1);jump(0);jump(2049);jump(1024);
    for(unsigned i=1;i<997;i++)jump((i*307%997)*a.frames/997);
    auto bad=a.frames;
    assert(!a.seek(bad,pcm));
    uint64_t mid=a.frames/2;
    untilCancel=2;
    assert(!a.seek(mid,pcm));
    failReset=true;
    assert(!a.seek(mid,pcm));
    failReset=false;
    jump(mid);
    a.close();
    printf("PASS %s, %u packet and pre-roll checks, %s\n",file,checks,exact?"exact unit":"aligned VBR");
}
void tableTests(){
    // Three irregular chunks, multiple stsc runs, gaps and 64-bit offsets.
    FILE* file=tmpfile();assert(file);
    auto integer=[&](unsigned v){
        for(int shift=24;shift>=0;shift-=8)fputc(v>>shift,file);
    };
    for(unsigned v:{1,2,1,3,1,1})integer(v);
    for(unsigned v:{96,103,112}){integer(0);integer(v);}
    for(unsigned v:{2,3,4,2,3})integer(v);
    for(int i=68;i<116;i++)fputc(i,file);
    m4a::Reader r{};
    r.source=file;r.length=r.mediaEnd=116;r.mediaStart=96;r.description=1;
    r.runs={0,2,0,0};r.offsets={24,3,0,0};r.offsetWidth=8;r.sizes={48,5,0,0};
    uint8_t b[8]{};
    unsigned starts[]={96,98,103,107,112};
    for(unsigned n:{4,1,3,0,2}){
        assert(r.seek(n) && r.cursor==starts[n] && r.sample==n);
        for(;n<5;++n)assert(r.read(b,sizeof b)>0 && b[0]==starts[n]);
        assert(!r.read(b,sizeof b));
    }
    r.fixedSize=2;
    assert(r.seek(3) && r.cursor==105);
    assert(!r.seek(5));
    r.fixedSize=0;
    r.sizes.loaded=0;
    assert(!fseek(file,48,SEEK_SET));integer(65535);fflush(file);
    assert(!r.seek(1));
    r.runs.loaded=0;
    assert(!fseek(file,4,SEEK_SET));integer(0);fflush(file);
    assert(!r.seek(3));
    r.close();fclose(file);
    puts("PASS M4A multi-run, co64, fixed/variable sizes and rejected bad tables");
}
int main(){
    checkFile("real.m4a",true);
    checkFile("real.aac",false);
    checkFile("equal.aac",true);
    checkFile("max.aac",true);
    Aac a{};assert(a.open("bad.aac"));
    uint64_t t=90*1024;
    assert(!a.seek(t,pcm));
    a.close();
    puts("PASS ADTS rejected inconsistent header");
    tableTests();
}
