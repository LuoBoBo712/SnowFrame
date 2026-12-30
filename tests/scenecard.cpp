#include <atomic>
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "gallery.h"
#include "close_meta.h"
#include "scenecard.h"

// Exercise the ESP allocation paths of the public scenes on the host.
// The optional fourth entry stays absent, including during rescans.
#define ESP_PLATFORM 1
constexpr unsigned MALLOC_CAP_SPIRAM=1,MALLOC_CAP_8BIT=2,MALLOC_CAP_INTERNAL=4;
void* heap_caps_malloc(size_t,int);
void* heap_caps_calloc(size_t n,size_t size,int flags){
    void* ptr=heap_caps_malloc(n*size,flags);
    if(ptr)memset(ptr,0,n*size);
    return ptr;
}
void heap_caps_free(void*);
unsigned heap_caps_get_free_size(int);
constexpr int ESP_OK=0,ESP_ERR_NO_MEM=1;
#define ESP_ERROR_CHECK(x) assert((x)==ESP_OK)
#define ESP_LOGI(tag,...) (void)sizeof(std::printf(__VA_ARGS__))
#define ESP_LOGW(tag,...) ESP_LOGI(tag,__VA_ARGS__)

// Use the actual renderer and actual binary packs. Interpose the four
// selection functions to ensure the worker never frees a published pack.
#define selectClose bindClose
#define selectWide bindWide
#define selectMeili bindMeili
#define selectNamcha bindNamcha
#include "../board/components/snow/frame.cpp"
#undef selectClose
#undef selectWide
#undef selectMeili
#undef selectNamcha
asm(".globl _binary_MEILI30_BIN_start\n.globl _binary_MEILI30_BIN_end\n.data\n.balign 16\n_binary_MEILI30_BIN_start:\n.incbin \"MEILI30.BIN\"\n_binary_MEILI30_BIN_end:\n.text\n");

namespace test {
using Byte=unsigned char;
struct File {
    const char* name;
    size_t size;
    Byte sha[32];
    Byte *bytes=nullptr;
    bool missing=false;
    int delta=0;
    unsigned opens=0;
};
File files[]={
#include "fixtures.h"
};
constexpr int internal=2;
File& pack(int id){assert(id==0||id==1);return files[id];}
File& find(const char* path){
    assert(!strncmp(path,"/tf/",4));
    for(auto& f:files)if(!strcmp(path+4,f.name))return f;
    std::abort();
}
void initFiles(){
    for(auto& f:files){
        FILE* in=fopen(f.name,"rb");assert(in);
        f.bytes=new Byte[f.size];
        assert(fread(f.bytes,1,f.size,in)==f.size && fgetc(in)==EOF);
        assert(!fclose(in));
    }
}
File *opened=nullptr;
size_t pos=0,total=0,resident=0,peak=0;
unsigned allocations=0,releases=0,stats=0,reads=0,checks=0;
Byte *live=nullptr;
const Byte *bound=nullptr;
int active=-1;
bool oom=false,badByte=false,shortRead=false,reject=false,openFail=false;
void (*interrupt)()=nullptr;
long long now=1000000;
void selected(int id,const Byte* p){
    if(id==internal)assert(p==scenecard::meiliData());
    else {
        assert(p==live && resident==pack(id).size && !opened);
        assert(!memcmp(p,pack(id).bytes,resident));
    }
    active=id;bound=p;
}
}
namespace snow {
bool selectClose(const unsigned char* p){
    if(test::reject || !bindClose(p))return false;
    test::selected(0,p);return true;
}
bool selectWide(bool far,const unsigned char* p){
    if(!bindWide(far,p))return false;
    test::selected(1,p);return true;
}
bool selectMeili(const unsigned char* p){
    if(!bindMeili(p))return false;
    test::selected(2,p);return true;
}
bool selectNamcha(const unsigned char* p){
    (void)p;std::abort(); // Missing scene must never reach the renderer.
}
}

namespace test {
struct CacheAllocation{void* ptr;size_t size;};
CacheAllocation cache[48]{};
size_t cacheBytes=0,sharedBytes=0;
}
void* heap_caps_malloc(size_t n,int){
    for(auto& item:test::cache)if(!item.ptr){
        item={std::malloc(n),n};assert(item.ptr);
        test::cacheBytes+=n;
        return item.ptr;
    }
    std::abort();
}
void* heap_caps_aligned_alloc(size_t align,size_t n,int caps){
    using namespace test;
    assert(!live && !resident && align==16 && (caps&MALLOC_CAP_SPIRAM));
    if(oom)return nullptr;
    live=static_cast<Byte*>(std::malloc(n));
    assert(live && !(uintptr_t(live)&15));
    resident=n;
    if(peak<n)peak=n;
    ++allocations;
    return live;
}
void heap_caps_free(void* p){
    using namespace test;
    if(!p)return;
    for(auto& item:cache)if(p==item.ptr){
        cacheBytes-=item.size;item={};
        std::free(p);return;
    }
    assert(p==live && p!=bound && resident);
    memset(live,0xdc,resident);
    std::free(live);live=nullptr;resident=0;++releases;
}
unsigned heap_caps_get_free_size(int){return 8*1024*1024-test::resident-test::cacheBytes;}
unsigned heap_caps_get_largest_free_block(int flags){return heap_caps_get_free_size(flags);}
long long esp_timer_get_time(){return test::now;}
struct fakeStat {long long st_size;unsigned st_mode;};
int fakeStat(const char* path,struct fakeStat* out){
    using namespace test;
    ++stats;
    if(!strncmp(path,"/tf/W",5)){errno=ENOENT;return -1;}
    File& f=find(path);
    if(f.missing){errno=ENOENT;return -1;}
    out->st_size=static_cast<long long>(f.size)+f.delta;
    out->st_mode=S_IFREG;
    return 0;
}
int fakeOpen(const char* path,int flags){
    using namespace test;
    assert(!opened && flags==O_RDONLY);
    File& f=find(path);
    if(openFail||f.missing){errno=ENOENT;return -1;}
    ++f.opens;opened=&f;pos=0;
    return 17;
}
int fakeClose(int fd){
    assert(fd==17 && test::opened);test::opened=nullptr;return 0;
}
ssize_t fakeRead(int fd,void* dest,size_t n){
    using namespace test;
    assert(fd==17 && opened && pos<=opened->size && live);
    assert(n<=4096 && !(uintptr_t(dest)&15));
    ++reads;
    if(pos+n>opened->size)n=opened->size-pos;
    if(shortRead && pos>0 && n)--n;
    memcpy(dest,opened->bytes+pos,n);
    if(badByte && pos==0 && n)static_cast<Byte*>(dest)[0]^=1;
    pos+=n;total+=n;now+=1500;
    if(interrupt){auto action=interrupt;interrupt=nullptr;action();}
    return ssize_t(n);
}
// Match each hashed byte to the fixture in order. This tests the worker's
// digest comparison and update coverage, not mbedTLS itself.
struct mbedtls_sha256_context {size_t pos;bool match;};
void mbedtls_sha256_init(mbedtls_sha256_context* c){*c={0,true};}
int mbedtls_sha256_starts(mbedtls_sha256_context*,int mode){assert(!mode);return 0;}
int mbedtls_sha256_update(mbedtls_sha256_context* c,const unsigned char* p,size_t n){
    auto f=test::opened;
    assert(f && c->pos+n<=f->size);
    if(memcmp(p,f->bytes+c->pos,n))c->match=false;
    c->pos+=n;return 0;
}
int mbedtls_sha256_finish(mbedtls_sha256_context* c,unsigned char* out){
    auto f=test::opened;assert(f && c->pos==f->size);
    memcpy(out,f->sha,32);
    if(!c->match)out[0]^=1;
    ++test::checks;return 0;
}
void mbedtls_sha256_free(mbedtls_sha256_context*){}

#undef stat
#define stat fakeStat
#define open fakeOpen
#define close fakeClose
#define read fakeRead
#include "../board/main/scenecard.cpp"
#undef read
#undef close
#undef open
#undef stat
#include "../board/main/gallery.cpp"
namespace test {
using gallery::Card;
void choose(int id){
    if(id==2)gallery::selectMeili();
    else if(id==3)gallery::selectNamcha();
    else gallery::select(id==1);
}
bool tick(){now+=33000;return gallery::service(now);}
void worker(bool mounted=true,bool busy=false){scenecard::service(mounted,busy);}
int visible(){
    auto s=gallery::status();
    assert(int(s.namcha)+int(s.far)+int(s.meili)<=1);
    return s.namcha?3:s.meili?2:s.far?1:0;
}
void expect(int id){
    assert(!gallery::loading() && active==id && visible()==id && !opened);
    assert(resident==(id==2?0:pack(id).size));
    assert(allocations==releases+unsigned(id!=2));
    assert((id==2&&bound==scenecard::meiliData())||(id!=2&&bound==live));
    if(!sharedBytes)sharedBytes=cacheBytes;
    assert(cacheBytes==sharedBytes);
    assert(!scenecard::namchaData());
    assert((id==0?bound:nullptr)==scenecard::closeData());
    assert((id==1?bound:nullptr)==scenecard::data());
    assert(!tick() && !gallery::loading());
}
void picture(int id){
    // Compare entire frames after reloading the same model. The test
    // never keeps a reference to a previously released pack.
    using namespace snow;
    static Pixel image[Width*Height],reference[3][Width*Height];
    static bool captured[3]{};
    View v{.45f,-.24f};
    prepareLight(defaultDay,demoSecond);prepareView(v,1.f);
    render(image,v,1.f,true,demoSecond,defaultDay);
    if(captured[id])assert(!memcmp(reference[id],image,sizeof image));
    else {
        for(int other=0;other<3;++other)
            if(captured[other])assert(memcmp(reference[other],image,sizeof image));
        memcpy(reference[id],image,sizeof image);captured[id]=true;
    }
}
void go(int id){
    const int previous=visible();
    const auto initial=total;
    choose(id);bool changed=tick();
    if(id!=2 && id!=previous){
        assert(!changed && gallery::loading() && !resident && visible()==previous);
        assert(!tick() && visible()==previous);
        worker();
        assert(gallery::loading() && visible()==previous && total-initial==pack(id).size);
        changed=tick();
    }else assert(total==initial);
    assert(changed==(previous!=id));
    expect(id);picture(id);
}
void rescan(){
    auto bytes=total;
    scenecard::scanned(true);
    assert(total==bytes);
}
void fail(int id,Card expected,bool busy=false,bool mounted=true){
    choose(id);tick();assert(gallery::loading());
    worker(mounted,busy);tick();expect(2);
    auto s=gallery::status();
    assert((id==0?s.closeCard:s.card)==expected);
    worker();expect(2);
}
// Fake an audio deadline on every chunk. No codec or sound output is used.
unsigned pumps=0,firstRead=0,cancelAt=0;
void pump(){
    assert(opened && gallery::loading() && !scenecard::finished());
    assert(!scenecard::data() && !scenecard::closeData() && !scenecard::namchaData());
    assert(reads-firstRead==pumps);
    assert(pos==(pumps*4096u<opened->size?pumps*4096u:opened->size));
    if(++pumps==1)worker(); // Nested service must neither load nor probe.
    if(pumps==cancelAt){choose(2);tick();}
}
unsigned blocks(int id){return unsigned((pack(id).size+4095)/4096);}
void interleave(int id,unsigned cancelOn=0,bool mounted=true,bool busy=true){
    choose(id);tick();assert(gallery::loading());
    firstRead=reads;pumps=0;cancelAt=cancelOn;
    scenecard::service(mounted,busy,pump);
    assert(!opened && scenecard::finished());
    tick();
}
void checkInterleaving(){
    auto count=checks;
    for(int id:{0,1}){
        interleave(id);expect(id);picture(id);++count;
        assert(pumps==blocks(id)+1 && reads-firstRead==pumps && checks==count);
    }
    go(2);
    interleave(0,0,true,false);expect(0);assert(!pumps);go(2);
    for(unsigned when:{1u,2u,blocks(1)+1}){
        count=checks;
        interleave(1,when);expect(2);
        assert(pumps==when && reads-firstRead==when-1 && checks==count);
        assert(gallery::status().card==Card::Ready);
    }
    interleave(1,0,false);expect(2);
    assert(!pumps && gallery::status().card==Card::Missing);
    gallery::probe();auto before=stats;
    interleave(0);expect(0);
    assert(stats==before && gallery::status().card==Card::Missing);
    worker();assert(stats==before+29 && gallery::status().card==Card::Ready);
    badByte=true;count=checks;interleave(1);badByte=false;expect(2);
    assert(pumps==blocks(1)+1 && checks==count+1 && gallery::status().card==Card::Error);
    shortRead=true;interleave(0);shortRead=false;expect(2);
    assert(pumps==2 && gallery::status().closeCard==Card::Error);
    gallery::probe();worker();interleave(1);expect(1);picture(1);go(2);
    assert(!live && allocations==releases);
    puts("Audio pump: all TF packs, 4 KiB + EOF, paused bypass, re-entry, deferred probe, cancellation, unmount, digest, short read and retry passed");
    printf("Including audio pump tests: %u allocations, %u frees\n",allocations,releases);
}
}
int main(){
    using namespace test;
    initFiles();
    gallery::init(true);assert(tick());expect(2);picture(2);
    scenecard::scanned(false);choose(1);worker(false);expect(2);
    assert(gallery::status().card==Card::Missing);
    rescan();worker();expect(2);
    assert(stats==30 && !total && !reads && !allocations);
    for(auto& f:files)assert(!f.opens);
    puts("Boot: Meili, 30 stat calls, zero TF reads, zero TF allocations");
    assert(gallery::status().namchaCard==Card::Missing);
    choose(3);expect(2);
    for(int i:{0,1,0,2,1,0,1,2,0,2}){
        choose(3);expect(visible());
        go(i);go(i);
        rescan();worker();expect(i);
    }
    assert(peak==wideSize);
    printf("Three public scenes: exact 480x480 replay, single TF slot peak %zu bytes, Meili 0 bytes\n",peak);
    pack(1).missing=true;pack(0).delta=-1;rescan();
    assert(gallery::status().closeCard==Card::Error && gallery::status().card==Card::Missing);
    choose(0);choose(1);expect(2);
    pack(1).missing=false;pack(0).delta=1;rescan();
    assert(gallery::status().closeCard==Card::Error && gallery::status().card==Card::Ready);
    pack(0).delta=0;rescan();go(0);
    scenecard::scanned(false);assert(tick());expect(2);
    rescan();tick();assert(gallery::loading());worker();tick();expect(0);
    go(2);
    choose(1);tick();pack(1).missing=true;worker();tick();expect(2);
    assert(gallery::status().card==Card::Missing);
    pack(1).missing=false;
    auto preProbeStats=stats;
    gallery::probe();worker();expect(2);
    assert(gallery::status().card==Card::Ready && stats==preProbeStats+29);
    puts("Rescan: missing, wrong size, active removal, recovery, picker retry and disappearance before open passed");
    badByte=true;auto count=checks;fail(0,Card::Error);assert(checks==count+1);badByte=false;
    // Opening the picker retries the cheap stat check. It must not
    // reload a previously rejected file without a new user selection.
    auto preProbeBytes=total;
    gallery::probe();worker();expect(2);
    assert(gallery::status().closeCard==Card::Ready && total==preProbeBytes);
    go(0);
    shortRead=true;fail(1,Card::Error);shortRead=false;
    choose(2);tick();rescan();go(1);
    openFail=true;fail(0,Card::Error);openFail=false;
    choose(2);tick();rescan();go(0);
    fail(1,Card::Missing,false,false);choose(2);tick();rescan();
    oom=true;fail(0,Card::Ready);oom=false;go(0);
    fail(1,Card::Ready,true);go(1);
    reject=true;fail(0,Card::Ready);reject=false;go(0);
    puts("Failures: digest mismatch, short read, open, unmount, OOM, busy audio and rejected pack recovered");
    auto before=total;
    choose(1);tick();choose(0);tick();worker();tick();
    assert(total==before && gallery::loading());worker();tick();expect(0);
    choose(1);tick();interrupt=[](){choose(0);tick();};worker();
    assert(total-before==pack(0).size+4096 && !live);tick();worker();tick();expect(0);
    choose(1);tick();worker();choose(2);tick();expect(2);
    choose(0);tick();choose(1);tick();choose(0);tick();worker();tick();worker();tick();expect(0);
    go(2);
    assert(!resident && allocations==releases);
    printf("Cancellation before/during/after read and A-B-A passed, %u allocations, %u frees\n",allocations,releases);
    checkInterleaving();
    assert(sharedBytes && cacheBytes==sharedBytes);
    puts("No cache growth or dangling TF slots across switches. Absent fourth pack ignored.");
    for(auto& f:files)delete[] f.bytes;
    for(auto& item:cache)std::free(item.ptr);
}
