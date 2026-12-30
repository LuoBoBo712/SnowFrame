#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdio>
#include "audio_out.h"
#include "music.h"
#include "play_order.h"
#include <cstring>
#include <strings.h>
#define ESP_LOGI(...) ((void)0)
uint32_t esp_random(){return 12583;}
#include "scenecard.h"

// No files, physical clocks, speakers or device connections. Each PCM block
// carries its own serial number so a skipped / repeated write fails the test.
using QueueHandle_t=void*;
using TickType_t=int;
struct StaticQueue_t {};
struct sdmmc_card_t {};
using portMUX_TYPE=int;
constexpr int portMUX_INITIALIZER_UNLOCKED=0, pdTRUE=1;
void portENTER_CRITICAL(int* lock){assert((*lock)++==0);}
void portEXIT_CRITICAL(int* lock){assert(--(*lock)==0);}
int pdMS_TO_TICKS(int n){return n;}
int64_t now=100;
int64_t esp_timer_get_time(){return now;}
unsigned priority=3;
void vTaskPrioritySet(void*,unsigned level){priority=level;}

namespace standby {
std::atomic<bool> dark{false};
bool busy=true; // worker acquires the media lock before its initial scan
unsigned releases=0;
int lastWait=-1;
void mediaBusy(bool active){
    if(busy&&!active)++releases;
    busy=active;
}
}

namespace audio_out {
bool active=false,failWrite=false,failStart=false;
unsigned starts=0,writes=0;
bool start(int rate,int){
    assert(standby::busy && !active && (rate==48000 || rate==44100));
    ++starts;
    active=!failStart;
    return active;
}
void stop(){active=false;}
void volume(int){assert(active);}
bool write(const int16_t* pcm,size_t frames){
    assert(standby::busy && active && priority==5 && frames>0 && pcm[0]==writes+1);
    if(failWrite)return false;
    ++writes;
    now+=frames*1000000/48000; // completion time, not the start of the write
    return true;
}
}

namespace scenecard {
using Pump=void(*)();
void (*onLoad)(Pump)=nullptr;
void service(bool mounted,bool busy,Pump pump){
    assert(standby::busy && mounted && busy==audio_out::active && bool(pump)==busy);
    if(onLoad)onLoad(pump);
}
}

namespace music {
namespace {
#include "clock.inc"

struct Decoder {
    bool opened=false,stopOnRead=false;
    int rate=48000;
    uint64_t length=80*block;
    unsigned seeks=0;
    bool failOnce=false,stopOnSeek=false;
    bool seek(uint64_t& frame){
        assert(opened && (!audio_out::active || frame==0));
        ++seeks;
        if(stopOnSeek){stopOnSeek=false;post(Command::Stop);}
        if(failOnce){failOnce=false;return false;}
        if(frame>=length)return false;
        remaining=unsigned(length-frame);
        // Reset the mock write sequence after discarding buffered PCM.
        reads=audio_out::writes;
        return true;
    }
    unsigned opens=0,reads=0,remaining=0;
    int16_t pcm[2*block]{};
    bool failAll=false;
    unsigned channels=2;
    int seconds(){return int(length/rate);}
    bool open(const char* file){
        assert(standby::busy);
        close();
        ++opens;
        if(failAll || strstr(file,"corrupt"))return false;
        rate=strstr(file,"44100")?44100:48000;
        opened=true;
        reads=audio_out::writes=0;
        remaining=unsigned(length);
        return true;
    }
    void close(){opened=false;}
    unsigned read(){
        assert(opened);
        if(stopOnRead){stopOnRead=false;post(Command::Stop);}
        if(!remaining)return 0;
        pcm[0]=int16_t(++reads);
        auto n=std::min(remaining,block);
        remaining-=n;
        return n;
    }
};
#include "state.inc"
std::atomic<bool> queryPending{false},seekCheck{false};
void checkFlac(){assert(false);}
void runLookup(){assert(false);}
void scan(){assert(false);}

Event queued{};
bool waiting=false;
void xQueueSend(void*,Event* e,int){assert(!waiting);queued=*e;waiting=true;}
bool xQueueReceive(void*,Event* e,TickType_t wait){
    assert(standby::busy==audio_out::active);
    assert(wait==(audio_out::active?0:(standby::dark.load()?420:45)));
    standby::lastWait=wait;
    if(!waiting)return false;
    waiting=false;
    *e=queued;
    return true;
}
#include "playback.inc"
void step(){
    do {
#include "iteration.inc"
    } while(false);
}
}
// Includes the closing brace for namespace music.
#include "public.inc"

using namespace music;
void check(State expected,int elapsed=0){
    auto s=status();
    assert(s.state==expected && s.elapsed==elapsed && s.index==0);
    assert(audio_out::active==(expected==State::Playing));
    assert(priority==(audio_out::active?5:3));
}
void play(bool enabled){
    post(Command::PlayPause,enabled?1:0);
    step();
}
void idle(State expected){
    const auto starts=audio_out::starts;
    for(int i=0;i<8;++i){now+=50000;step();check(expected);}
    assert(!decoder->opened && starts==audio_out::starts);
}

int main(){
    Track playlist[]={{"/tf/first.flac"},{"/tf/music/second.MP3"},
                      {"/tf/music/风雪.44100.wav"},{"/tf/corrupt.m4a"}};
    Decoder fake;
    sdmmc_card_t mounted;
    card=&mounted;decoder=&fake;tracks=playlist;q=&qStorage;
    state.count=2;
    change(State::Ready);
    idle(State::Ready);
    assert(!audio_out::starts && !fake.opens);
    assert(standby::lastWait==45);
    standby::dark=true;
    idle(State::Ready);
    assert(standby::lastWait==420 && !audio_out::starts && !fake.opens);

    play(true);check(State::Playing);
    play(false);check(State::Paused);
    play(true);check(State::Playing);
    assert(fake.opens==1 && fake.reads==1 && !audio_out::writes);
    const auto locked=standby::releases;
    scenecard::onLoad=[](scenecard::Pump feed){
        feed(); // First block is already decoded.
        assert(audio_out::writes==1 && decoder->reads==1);
        for(unsigned i=1;i<42;++i){
            now+=4999;feed();assert(audio_out::writes==i);
            ++now;feed();assert(audio_out::writes==i+1);
        }
        check(State::Playing,1);
    };
    step();
    scenecard::onLoad=nullptr;
    assert(standby::lastWait==0 && standby::busy && standby::releases==locked);
    assert(audio_out::writes==43);
    play(false);check(State::Paused,1);
    const auto held=position;
    now+=30000000;step();check(State::Paused,1);
    assert(held==position && fake.opened && fake.reads==43);
    assert(standby::lastWait==420 && standby::releases==locked+1);
    standby::dark=false;
    step();check(State::Paused,1);
    assert(standby::lastWait==45 && held==position);
    std::puts("PASS standby: extended idle/paused waits, continuous audio lock during dark playback and TF load, wake");
    play(true);step();check(State::Playing,1);
    assert(position==held+block && fake.opens==1);
    std::puts("PASS silent worker: manual start, rapid pause, 5 ms TF pump, elapsed time and resume");

    fake.remaining=73;
    step();assert(position==held+block+73);
    step();idle(State::Ready);
    play(true);step();fake.remaining=0;
    play(false);play(true);idle(State::Ready);
    std::puts("PASS EOF: partial final block and pause at EOF return to Ready without advancing");

    play(true);
    scenecard::onLoad=[](scenecard::Pump feed){
        post(Command::PlayPause,1); // Queued before shutdown, stale afterwards.
        post(Command::Stop);
        feed();check(State::Ready);
        now+=9000;feed();assert(!audio_out::writes);
    };
    step();
    scenecard::onLoad=nullptr;
    idle(State::Ready);
    play(true);step();
    fake.stopOnRead=true;
    step();step();idle(State::Ready);
    assert(audio_out::writes==1);
    std::puts("PASS shutdown: stop on TF callback or during decode, discard stale start");

    play(true);
    audio_out::failWrite=true;
    step();idle(State::Error);
    audio_out::failWrite=false;
    change(State::Ready);
    audio_out::failStart=true;
    play(true);idle(State::Error);
    assert(!buffered);
    std::puts("PASS output errors: release resources, normal priority, no automatic retry");

    audio_out::failStart=false;
    fake.length=257*48000;
    state.duration=257;
    change(State::Ready);
    auto jump=[](int val){post(Command::Seek,val);step();};
    const auto starts=audio_out::starts;
    jump(-1);jump(1001);
    assert(!state.seekSerial && !decoder->opened);
    state.duration=0;
    jump(500);check(State::Ready);
    assert(!state.seekSerial);
    state.duration=257;
    jump(750);check(State::Ready,192);
    assert(readySeek==750 && !decoder->opened && starts==audio_out::starts && !fake.seeks);
    play(true);check(State::Playing,192);
    assert(position==fake.length*3/4 && buffered==block && fake.seeks==1);
    step();
    jump(250);check(State::Playing,64);
    assert(position==fake.length/4 && buffered==block);
    step();check(State::Playing,64);
    play(false);check(State::Paused,64);
    const unsigned pausedStarts=audio_out::starts;
    jump(500);check(State::Paused,128);
    assert(position==fake.length/2 && buffered==block);
    jump(0);check(State::Paused,0);
    jump(1000);check(State::Paused,256);
    assert(position==fake.length-12000 && audio_out::starts==pausedStarts);
    fake.failOnce=true;
    jump(880);check(State::Paused,256);
    assert(position==fake.length-12000 && audio_out::starts==pausedStarts);
    play(true);step();
    assert(position==fake.length-12000+block);
    for(int i=0;i<15;i++)step();
    idle(State::Ready);
    assert(readySeek==-1 && !position && !buffered);
    std::puts("PASS seek: silent preset, forward/back, endpoints, paused jump, resume and failed seek rollback");

    auto serial=state.seekSerial;
    post(Command::Seek,399);
    state.index=1;step();state.index=0;
    assert(state.seekSerial==serial && readySeek==-1);
    jump(900);post(Command::Stop);step();idle(State::Ready);
    assert(readySeek==-1);
    play(true);step();
    const auto before=audio_out::starts;
    fake.stopOnSeek=true;
    jump(500);step();idle(State::Ready);
    assert(audio_out::starts==before);
    std::puts("PASS seek guards: stale track, unknown duration, invalid range, stop while seeking, no restart");

    state.count=4;
    state.revision=13;
    choose(0);
    Entry row{};
    assert(entry(2,13,row) && !strcmp(row.title,"风雪.44100") && !strcmp(row.format,"WAV"));
    assert(entry(1,13,row) && !strcmp(row.title,"second") && !strcmp(row.format,"MP3"));
    assert(!entry(1,12,row) && !*row.title && !entry(4,13,row) && !entry(-1,13,row));
    auto pick=[](int pos){music::select(pos,13);step();};
    auto setMode=[](Mode mode){post(Command::SetMode,int(mode));step();assert(status().mode==mode);};
    auto finish=[](){assert(output);if(buffered)step();decoder->remaining=0;step();};
    const auto stopped=audio_out::starts;
    music::select(1,12);step();check(State::Ready);
    post(Command::SetMode,9);step();assert(status().mode==Mode::Once);
    setMode(Mode::RepeatAll);
    pick(1);assert(status().index==1 && status().state==State::Ready);
    assert(!audio_out::active && !fake.opened && audio_out::starts==stopped);
    pick(3);assert(status().state==State::Error && !audio_out::active);
    pick(0);check(State::Ready);
    play(true);step();
    const auto activeStarts=audio_out::starts;
    pick(1);assert(status().index==1 && output && audio_out::starts==activeStarts);
    step();
    pick(2);assert(status().index==2 && output && audio_out::starts==activeStarts+1);
    step();play(false);pick(0);check(State::Paused);
    assert(!audio_out::active && audio_out::starts==activeStarts+1);
    play(true);step();
    finish();assert(status().index==1 && output);
    finish();assert(status().index==2 && output);
    finish();check(State::Playing); // index 3 is unreadable, wrap to zero
    setMode(Mode::RepeatOne);
    finish();check(State::Playing);
    step();fake.remaining=0;play(false);play(true);check(State::Playing);
    post(Command::Next);step();assert(status().index==1 && output);
    post(Command::Previous);step();check(State::Playing);
    std::puts("PASS playlist: revisions, filenames, idle/paused selection, active switch, new rate, repeat, wrap and bad entry");

    state.count=3;
    setMode(Mode::Shuffle);
    finish();int second=status().index;
    finish();int third=status().index;
    assert(second!=0 && third!=0 && third!=second);
    post(Command::Previous);step();assert(status().index==second);
    post(Command::Next);step();assert(status().index==third);
    finish();assert(status().index!=third);
    pick(0);
    setMode(Mode::RepeatAll);
    state.count=1;
    finish();check(State::Playing);
    setMode(Mode::Shuffle);
    finish();check(State::Playing);
    setMode(Mode::Once);
    finish();idle(State::Ready);
    state.count=4;
    setMode(Mode::RepeatAll);
    play(true);step();
    fake.failAll=true;
    const auto failedAt=fake.opens;
    finish();
    assert(!output && status().state==State::Error && fake.opens-failedAt==4);
    fake.failAll=false;
    pick(0);
    play(true);step();
    fake.stopOnRead=true;
    pick(1);step();
    assert(status().state==State::Ready && !output && !fake.opened);
    std::puts("PASS playlist: shuffle previous/next, one-file loops, stop once, bounded failures, interrupted selection");
}
