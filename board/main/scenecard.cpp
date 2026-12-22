#include "scenecard.h"
#include "wide_meta.h"
#include "namcha_meta.h"
#include "meili_meta.h"
#include "close_meta.h"
#include <atomic>
#include <initializer_list>
#include <cerrno>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "mbedtls/sha256.h"

extern "C" const unsigned char meiliStart[] asm("_binary_MEILI30_BIN_start");
extern "C" const unsigned char meiliEnd[] asm("_binary_MEILI30_BIN_end");

namespace scenecard {
namespace {
using gallery::Card;
constexpr char tag[]="gongga";
constexpr unsigned chunk=4096;
static_assert(namchaSize>0 && sizeof(namchaSHA)==32);
static_assert(wideSize>0 && sizeof(wideSHA)==32);
static_assert(closeSize>0 && sizeof(closeSHA)==32);

struct Asset {
    const char *label,*path;
    unsigned size;
    const unsigned char *sha;
    std::atomic<Card> state{Card::Checking};
};
Asset namcha{"namcha","/tf/NAMCHA.BIN",namchaSize,namchaSHA};
Asset nearView{"close","/tf/GGCLOSE.BIN",closeSize,closeSHA};
Asset wide{"wide","/tf/GGWIDE.BIN",wideSize,wideSHA};

// Single producer / consumer. Publishing Requested hands the slot to
// music's worker. Publishing Finished hands it back to the render task,
// including on failures. The worker never frees a published payload.
enum class Phase { Idle, Requested, Reading, Finished };
std::atomic<Phase> phase{Phase::Idle};
std::atomic<bool> cancelled{false}, probePending{false};
Asset* target=nullptr;
unsigned char* packet=nullptr;

const unsigned char* bytes(const Asset& a){
    return phase.load()==Phase::Finished && target==&a && !cancelled.load()
           && a.state.load()==Card::Ready ? packet : nullptr;
}
bool readAndHash(int fd,mbedtls_sha256_context& ctx,unsigned char* scratch,unsigned n){
    return read(fd,scratch,n)==ssize_t(n) && mbedtls_sha256_update(&ctx,scratch,n)==0;
}
// Keep the aligned SD read buffer on the internal task stack, but retire
// its whole frame before the next decoder call, even under -O3.
__attribute__((noinline)) bool readChunk(int fd,mbedtls_sha256_context& ctx,
                                        unsigned char* dest,unsigned n){
    alignas(16) unsigned char scratch[chunk];
    if(!readAndHash(fd,ctx,scratch,n))return false;
    memcpy(dest,scratch,n);
    return true;
}
bool readChecked(const Asset& asset,const char* file,unsigned char* dest,unsigned char* scratch,
                 void (*yieldAudio)()=nullptr){
    int fd=open(file,O_RDONLY);
    if(fd<0)return false;
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    bool ok=mbedtls_sha256_starts(&ctx,0)==0;
    const auto beforeRead=[&](){
        if(!dest)return true;
        if(cancelled.load())return false;
        if(!yieldAudio)return true;
        yieldAudio();
        return !cancelled.load();
    };
    for(unsigned pos=0;ok && pos<asset.size;){
        if(!beforeRead()){ok=false;break;}
        unsigned n=asset.size-pos<chunk?asset.size-pos:chunk;
        ok=dest?readChunk(fd,ctx,dest+pos,n):readAndHash(fd,ctx,scratch,n);
        pos+=n;
    }
    unsigned char digest[32];
    alignas(16) unsigned char trailing;
    ok=ok && beforeRead() && read(fd,dest?&trailing:scratch,1)==0 && mbedtls_sha256_finish(&ctx,digest)==0 &&
        memcmp(digest,asset.sha,sizeof digest)==0;
    mbedtls_sha256_free(&ctx);
    return close(fd)==0 && ok;
}

void probe(Asset& a,bool mounted){
    struct stat st{};
    Card state=Card::Missing;
    if(mounted){
        if(stat(a.path,&st)==0){
            state=S_ISREG(st.st_mode) && uint64_t(st.st_size)==a.size ? Card::Ready : Card::Error;
        }
        else if(errno!=ENOENT)state=Card::Error;
    }
    a.state.store(state);
}
void load(Asset& a,bool mounted,bool busy,void (*yieldAudio)()){
    if(!mounted){a.state.store(Card::Missing);return;}
    if(cancelled.load() || a.state.load()!=Card::Ready)return;
    // Do not starve the audio decoder or wait on it indefinitely. A busy
    // or low-memory response leaves the menu entry available for retry.
    if(busy && !yieldAudio){ESP_LOGW(tag,"TF %s busy",a.label);return;}
    const auto t=esp_timer_get_time();
    auto* dest=static_cast<unsigned char*>(
        heap_caps_aligned_alloc(16,a.size,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!dest){
        ESP_LOGW(tag,"TF %s error reason=psram largestPSRAM=%u KiB",a.label,
                 unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)/1024));
        return;
    }
    if(!readChecked(a,a.path,dest,nullptr,busy?yieldAudio:nullptr) || cancelled.load()){
        heap_caps_free(dest);
        if(!cancelled.load()){
            struct stat st{};
            a.state.store(stat(a.path,&st)!=0 && errno==ENOENT ? Card::Missing : Card::Error);
            ESP_LOGW(tag,"TF %s error reason=read_or_sha256",a.label);
        }
        return;
    }
    packet=dest;
    ESP_LOGI(tag,"TF %s ready bytes=%u sha256=ok source=card installed=0 freePSRAM=%u KiB load_ms=%u",
             a.label,a.size,freePSRAM(),unsigned((esp_timer_get_time()-t)/1000));
}
}
unsigned freePSRAM(){return unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)/1024);}
void request(int scene){
    target=scene==gallery::Namcha?&namcha:scene==gallery::Wide?&wide:&nearView;
    cancelled.store(false);
    phase.store(Phase::Requested);
}
void requestProbe(){probePending.store(true);}
void cancel(){cancelled.store(true);}
bool finished(){return phase.load()==Phase::Finished;}
void release(){
    if(packet)heap_caps_free(packet);
    packet=nullptr;
    target=nullptr;
    phase.store(Phase::Idle);
}
const unsigned char* data(){return bytes(wide);}
gallery::Card status(){return wide.state.load();}
const unsigned char* closeData(){return bytes(nearView);}
gallery::Card closeStatus(){return nearView.state.load();}
const unsigned char* meiliData(){return meiliStart;}
gallery::Card meiliStatus(){
    return !(uintptr_t(meiliStart)&3) && uintptr_t(meiliEnd)-uintptr_t(meiliStart)==meiliSize
         ? Card::Ready:Card::Error;
}
const unsigned char* namchaData(){return bytes(namcha);}
gallery::Card namchaStatus(){return namcha.state.load();}
void scanned(bool mounted){
    probePending.store(false);
    nearView.state.store(Card::Checking);
    wide.state.store(Card::Checking);
    namcha.state.store(Card::Checking);
    probe(nearView,mounted);
    probe(wide,mounted);
    probe(namcha,mounted);
    ESP_LOGI(tag,"TF index close=%u wide=%u namcha=%u freePSRAM=%u KiB",
             unsigned(closeStatus()),unsigned(status()),unsigned(namchaStatus()),freePSRAM());
}
void service(bool mounted,bool busy,void (*yieldAudio)()){
    const auto step=phase.load();
    if(step==Phase::Reading)return; // Do not re-enter or consume a pending probe in the pump.
    if(step==Phase::Requested){
        phase.store(Phase::Reading);
        load(*target,mounted,busy,yieldAudio);
        phase.store(Phase::Finished);
        return;
    }
    if(!busy && probePending.exchange(false) && mounted){
        // Only revisit failed entries once per picker opening. No file
        // opens, heap allocations or rechecks of working scenes.
        for(auto* a : {&nearView,&wide,&namcha}){
            const auto s=a->state.load();
            if(s==Card::Missing || s==Card::Error)probe(*a,true);
        }
    }
}
}
