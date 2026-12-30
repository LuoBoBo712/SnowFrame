#include "scenecard.h"
#include "wide_meta.h"
#include "everest_meta.h"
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
static_assert(sizeof(worlds)/sizeof(worlds[0])==28);
static_assert(wideSize>0 && sizeof(wideSHA)==32);
static_assert(closeSize>0 && sizeof(closeSHA)==32);

struct Asset {
    const char *label,*path;
    unsigned size;
    const unsigned char *sha;
    std::atomic<Card> state{Card::Checking};
};
Asset views[]={
    {"W04","/tf/W04.BIN",worlds[0].size,worlds[0].sha},
    {"W05","/tf/W05.BIN",worlds[1].size,worlds[1].sha},
    {"W06","/tf/W06.BIN",worlds[2].size,worlds[2].sha},
    {"W07","/tf/W07.BIN",worlds[3].size,worlds[3].sha},
    {"W08","/tf/W08.BIN",worlds[4].size,worlds[4].sha},
    {"W09","/tf/W09.BIN",worlds[5].size,worlds[5].sha},
    {"W10","/tf/W10.BIN",worlds[6].size,worlds[6].sha},
    {"W11","/tf/W11.BIN",worlds[7].size,worlds[7].sha},
    {"W12","/tf/W12.BIN",worlds[8].size,worlds[8].sha},
    {"W13","/tf/W13.BIN",worlds[9].size,worlds[9].sha},
    {"W14","/tf/W14.BIN",worlds[10].size,worlds[10].sha},
    {"W15","/tf/W15.BIN",worlds[11].size,worlds[11].sha},
    {"W16","/tf/W16.BIN",worlds[12].size,worlds[12].sha},
    {"W17","/tf/W17.BIN",worlds[13].size,worlds[13].sha},
    {"W18","/tf/W18.BIN",worlds[14].size,worlds[14].sha},
    {"W19","/tf/W19.BIN",worlds[15].size,worlds[15].sha},
    {"W20","/tf/W20.BIN",worlds[16].size,worlds[16].sha},
    {"W21","/tf/W21.BIN",worlds[17].size,worlds[17].sha},
    {"W22","/tf/W22.BIN",worlds[18].size,worlds[18].sha},
    {"W23","/tf/W23.BIN",worlds[19].size,worlds[19].sha},
    {"W24","/tf/W24.BIN",worlds[20].size,worlds[20].sha},
    {"W25","/tf/W25.BIN",worlds[21].size,worlds[21].sha},
    {"W26","/tf/W26.BIN",worlds[22].size,worlds[22].sha},
    {"W27","/tf/W27.BIN",worlds[23].size,worlds[23].sha},
    {"W28","/tf/W28.BIN",worlds[24].size,worlds[24].sha},
    {"W29","/tf/W29.BIN",worlds[25].size,worlds[25].sha},
    {"W30","/tf/W30.BIN",worlds[26].size,worlds[26].sha},
    {"W31","/tf/W31.BIN",worlds[27].size,worlds[27].sha},
};
Asset nearView{"close","/tf/GRCLOSE.BIN",closeSize,closeSHA};
Asset wide{"wide","/tf/GRWIDE.BIN",wideSize,wideSHA};
Asset* const tfAssets[]={&nearView,&wide,&views[0],&views[1],&views[2],&views[3],&views[4],&views[5],&views[6],&views[7],&views[8],&views[9],&views[10],&views[11],&views[12],&views[13],&views[14],&views[15],&views[16],&views[17],&views[18],&views[19],&views[20],&views[21],&views[22],&views[23],&views[24],&views[25],&views[26],&views[27]};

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
        if(!dest)return true; // The separate installer never pumps audio.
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
    target=scene>=4 && scene<=31?&views[scene-4]:
           scene==gallery::Wide?&wide:&nearView;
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
const unsigned char* namchaData(){return nullptr;}
gallery::Card namchaStatus(){return Card::Missing;}
const unsigned char* everestData(){return target?bytes(*target):nullptr;}
gallery::Card everestStatus(){return views[0].state.load();}
gallery::Card worldStatus(int scene){
    return scene>=4 && scene<=31?views[scene-4].state.load():Card::Error;
}
void scanned(bool mounted){
    probePending.store(false);
    for(auto* a:tfAssets)a->state.store(Card::Checking);
    for(auto* a:tfAssets)probe(*a,mounted);
    ESP_LOGI(tag,"TF index close=%u wide=%u namcha=%u everest=%u freePSRAM=%u KiB",
             unsigned(closeStatus()),unsigned(status()),unsigned(namchaStatus()),
             unsigned(everestStatus()),freePSRAM());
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
        for(auto* a:tfAssets){
            const auto s=a->state.load();
            if(s==Card::Missing || s==Card::Error)probe(*a,true);
        }
    }

}
}
