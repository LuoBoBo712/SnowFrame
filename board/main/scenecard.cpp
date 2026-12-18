#include "scenecard.h"
#include "wide_meta.h"
#include "meili_meta.h"
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "mbedtls/sha256.h"

extern "C" const unsigned char installStart[] asm("_binary_GGINSTALL_BIN_start");
extern "C" const unsigned char installEnd[] asm("_binary_GGINSTALL_BIN_end");
extern "C" const unsigned char installMeiliStart[] asm("_binary_MEILI30_BIN_start");
extern "C" const unsigned char installMeiliEnd[] asm("_binary_MEILI30_BIN_end");

namespace scenecard {
namespace {
using gallery::Card;
constexpr char tag[]="gongga";
constexpr unsigned chunk=4096;
static_assert(wideSize>0 && sizeof(wideSHA)==32);
static_assert(meiliSize>0 && sizeof(meiliSHA)==32);

struct Asset {
    const char *label,*path,*prefix;
    unsigned size;
    const unsigned char *sha,*first,*last;
    std::atomic<bool> pending{false};
    std::atomic<Card> state{Card::Checking};
    // Only the TF worker initializes this pointer, before publishing Ready.
    // A later rescan checks the file again without touching live pixels.
    const unsigned char* verified=nullptr;
    const unsigned char* data() const {
        return state.load()==Card::Ready?verified:nullptr;
    }
};
Asset meili{"meili","/tf/MEILI30.BIN","MLI",meiliSize,meiliSHA,installMeiliStart,installMeiliEnd};
Asset wide{"wide","/tf/GGWIDE.BIN","GGW",wideSize,wideSHA,installStart,installEnd};

bool readChecked(const Asset& asset,const char* file,unsigned char* dest,unsigned char* scratch){
    int fd=open(file,O_RDONLY);
    if(fd<0)return false;
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    bool ok=mbedtls_sha256_starts(&ctx,0)==0;
    for(unsigned pos=0;ok && pos<asset.size;){
        unsigned n=asset.size-pos<chunk?asset.size-pos:chunk;
        ok=read(fd,scratch,n)==ssize_t(n) && mbedtls_sha256_update(&ctx,scratch,n)==0;
        if(ok && dest)memcpy(dest+pos,scratch,n);
        pos+=n;
    }
    unsigned char digest[32];
    ok=ok && read(fd,scratch,1)==0 && mbedtls_sha256_finish(&ctx,digest)==0 &&
        memcmp(digest,asset.sha,sizeof digest)==0;
    mbedtls_sha256_free(&ctx);
    return close(fd)==0 && ok;
}

bool absent(const char* file){
    struct stat st{};
    return stat(file,&st)!=0 && errno==ENOENT;
}

// Fixed destinations and explicit commands only. Renderer data always
// comes from the verified final file, including immediately after install.
bool install(const Asset& asset,unsigned char* scratch){
    if(uintptr_t(asset.last)-uintptr_t(asset.first)!=asset.size)return false;
    char temp[24];
    int fd=-1;
    for(int i=0;i<32 && fd<0;i++){
        snprintf(temp,sizeof temp,"/tf/%s%02d.TMP",asset.prefix,i);
        fd=open(temp,O_WRONLY|O_CREAT|O_EXCL,0600);
        if(fd<0 && errno!=EEXIST)return false;
    }
    if(fd<0)return false;
    ESP_LOGI(tag,"TF %s installing bytes=%u",asset.label,asset.size);
    bool ok=true;
    for(unsigned pos=0;ok && pos<asset.size;){
        unsigned n=asset.size-pos<chunk?asset.size-pos:chunk;
        memcpy(scratch,asset.first+pos,n);
        ok=write(fd,scratch,n)==ssize_t(n);
        pos+=n;
    }
    if(ok)ok=fsync(fd)==0;
    if(close(fd))ok=false;
    // ESP-IDF FAT VFS uses f_rename, which rejects an existing target.
    if(ok && readChecked(asset,temp,nullptr,scratch) && absent(asset.path) &&
       rename(temp,asset.path)==0)return true;
    unlink(temp); // only the exclusive file this invocation created
    return false;
}

void failure(Asset& asset,const char* reason){
    ESP_LOGW(tag,"TF %s error reason=%s largestPSRAM=%u KiB",asset.label,reason,
             unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)/1024));
    asset.state.store(Card::Error);
}
void load(Asset& asset,bool mounted,bool requested){
    if(!mounted || (!requested && absent(asset.path))){
        ESP_LOGI(tag,"TF %s missing card=%d",asset.label,int(mounted));
        asset.state.store(Card::Missing);
        return;
    }
    // Even on explicit install, the only action for an existing file is
    // verification. A failed stat other than ENOENT never enables writes.
    const bool create=requested && absent(asset.path);
    auto* dest=asset.verified?nullptr:static_cast<unsigned char*>(
        heap_caps_aligned_alloc(16,asset.size,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!asset.verified && !dest){failure(asset,"psram");return;}
    alignas(16) unsigned char scratch[chunk];
    if(create && !install(asset,scratch)){
        if(dest)heap_caps_free(dest);
        failure(asset,"install");return;
    }
    if(!readChecked(asset,asset.path,dest,scratch)){
        if(dest)heap_caps_free(dest);
        failure(asset,"read_or_sha256");return;
    }
    if(dest)asset.verified=dest;
    asset.state.store(Card::Ready);
    ESP_LOGI(tag,"TF %s ready bytes=%u sha256=ok source=card installed=%d freePSRAM=%u KiB",
             asset.label,asset.size,int(create),unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)/1024));
}
void serviceOne(Asset& asset,bool mounted,bool busy){
    if(!asset.pending.exchange(false))return;
    if(busy){ESP_LOGW(tag,"TF %s error reason=audio_busy",asset.label);return;}
    load(asset,mounted,true);
}
}
const unsigned char* data(){return wide.data();}
gallery::Card status(){return wide.state.load();}
void requestInstall(){wide.pending.store(true);}
const unsigned char* meiliData(){return meili.data();}
gallery::Card meiliStatus(){return meili.state.load();}
void requestMeiliInstall(){meili.pending.store(true);}
void scanned(bool mounted){
    meili.state.store(Card::Checking);
    wide.state.store(Card::Checking);
    load(meili,mounted,false);
    load(wide,mounted,false);
}
void service(bool mounted,bool busy){
    serviceOne(meili,mounted,busy);
    serviceOne(wide,mounted,busy);
}
}
