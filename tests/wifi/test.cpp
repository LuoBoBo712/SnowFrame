#include "mock.h"
#include "provision.cpp"
using namespace provision;
using namespace sim;

// Only generated test bytes. No network identifier or secret is logged.
static Profile fake(unsigned n,unsigned revision=0){
    Profile p{};
    memset(p.name,int('A'+n),n==9?32:7);
    memset(p.password,int('a'+revision),8);
    return p;
}
static void ip(esp_netif_t* net=&simStation){
    ip_event_got_ip_t got{net,{{1}}};
    event(nullptr,IP_EVENT,IP_EVENT_STA_GOT_IP,&got);
}
void sim::drop(){
    linked=address=false;
    event(nullptr,WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,nullptr);
}
static void join(const Profile& p){
    address=linked=true;
    memcpy(joined,p.name,33);
    ip();
}
static void manual(const Profile& p,bool success=true){
    candidate=p;phase=Phase::Pending;tryAt=0;checkAttempt(0);
    assert(phase==Phase::Checking&&!online());
    join(p);checkAttempt(1);
    assert((phase==Phase::Stored)==success&&online()==(success&&!dropAtCommit));
    Profile erased{};
    assert(!memcmp(&erased,&candidate,sizeof candidate));
}
static void reset(){
    stopRadio();
    saved={};
    readSaved();
}
// Execute the actual worker synchronously. A simulated RTOS wait is a point
// where another task can close setup, finish HTTP or request a wake.
struct Done {};
static void standbyCycle(){
    assert(online()&&on);
    setStandby(true);assert(standbyReady()); // no radio worker to wait for
    setStandby(false);assert(!standbyReady());
    init(true);
    startServices(0);
    assert(servicesStarted&&owner);
    static const unsigned before=stops,attempts=connects,writes=sets;
    static int step=0;
    phase=Phase::Idle;listener=10;expiry=10*second;
    setStandby(true);setStandby(true);
    assert(!standbyReady()&&notifications==1);
    onWait=[](int ticks){
        switch(step++){
        case 0: // A live setup page defers shutdown.
            assert(ticks==25&&on&&!paused&&!standbyReady()&&stops==before);
            listener=-1;requestActive=true;break;
        case 1: // Pause new work; leave the in-flight request alone.
            assert(ticks==100&&paused&&on&&!standbyReady()&&stops==before);
            requestActive=false;stopResult=-1;break;
        case 2: // Do not acknowledge standby if the driver is still running.
            assert(ticks==100&&on&&!standbyReady()&&stops==before+1&&!syncStops);
            stopResult=ESP_OK;break;
        case 3:
            assert(ticks==portMAX_DELAY&&standbyReady()&&!on&&!online()&&paused);
            assert(stops==before+2&&syncStops==1&&connects==attempts);
            setStandby(false);setStandby(false);
            assert(!standbyReady()&&notifications==2);break;
        case 4:
            assert(ticks==180&&on&&retry.waiting&&connects==attempts+1);
            assert(!online()&&!syncStarts&&!strcmp(target,saved.entries[0].name));
            join(saved.entries[0]);break;
        case 5:
            assert(ticks==180&&online()&&!paused&&syncStarts==1&&sets==writes);
            setStandby(true);requestActive=true;break;
        case 6: // Wake before HTTP has finished: no disconnect needed.
            assert(ticks==100&&paused&&!standbyReady());
            requestActive=false;setStandby(false);break;
        case 7:
            assert(ticks==180&&online()&&on&&!paused&&!standbyReady());
            assert(stops==before+2&&connects==attempts+1&&syncStops==1&&sets==writes);
            throw Done{};
        default:assert(false);
        }
    };
    try{worker(nullptr);assert(false);}catch(const Done&){}
    onWait=nullptr;
    puts("Standby: active setup, HTTP deferral, radio stop retry, parked wait, reconnect, SNTP and early wake OK.");
}
int main(){
    reset();autoConnect(0);
    assert(!saved.count&&!connects&&!on);
    separate=true;older=fake(0);memset(older.password,0,sizeof older.password);
    reset();assert(saved.count==1&&!saved.entries[0].password[0]);
    legacy=true;old=fake(1);
    reset();assert(saved.count==1&&saved.entries[0].name[0]==old.name[0]);
    length=sizeof flash;flash.count=10;
    reset();assert(saved.count==1&&saved.entries[0].name[0]==old.name[0]);
    flash.count=1;flash.entries[0]=fake(4);--length;
    reset();assert(saved.count==1&&saved.entries[0].name[0]==old.name[0]);
    ++length;flash.format=0;reset();assert(saved.entries[0].name[0]==old.name[0]);
    flash.format=2;flash.count=2;flash.entries[1]=flash.entries[0];
    reset();assert(saved.count==1&&saved.entries[0].name[0]==old.name[0]);
    puts("Empty startup, both legacy formats, truncated, unknown, duplicate and malformed records OK.");
    autoConnect(0);assert(connects==1&&retry.waiting);
    join(fake(4));autoConnect(1);assert(!online()&&!sets);
    drop();autoConnect(2);assert(retry.at==2+5*second);
    assert(!sets&&!online());autoConnect(retry.at);join(old);autoConnect(6*second);
    assert(online()&&!sets);
    for(int i=0;i<100;++i){
        drop();autoConnect(0);assert(retry.waiting);join(old);autoConnect(1);
        assert(online()&&!sets);
    }
    puts("Legacy association, wrong identity, 100 repeated reconnects without flash writes OK.");
    stopRadio();startRadio();
    candidate=fake(2);phase=Phase::Pending;tryAt=0;checkAttempt(0);
    assert(phase==Phase::Checking);
    ip(&simAP);checkAttempt(1);assert(!sets&&!online());
    join(old);checkAttempt(2);assert(!sets&&!online());
    join(candidate);address=false;checkAttempt(3);assert(!sets&&!online());
    checkAttempt(22*second);
    assert(phase==Phase::Failed&&saved.count==1&&!sets);
    manual(fake(2));assert(sets==1&&commits==1&&saved.count==2);
    manual(fake(2));assert(sets==1);
    manual(fake(2,1));assert(sets==2&&saved.count==2&&saved.entries[0].password[0]=='b');
    reset();assert(saved.valid()&&saved.count==2&&saved.entries[0].password[0]=='b');
    const Book original=saved;
    denyWrite=true;manual(fake(2,2),false);denyWrite=false;
    assert(!memcmp(&saved,&original,sizeof original)&&phase==Phase::StorageError);
    denyCommit=true;manual(fake(3),false);denyCommit=false;
    assert(!memcmp(&saved,&original,sizeof original)&&phase==Phase::StorageError);
    reset();assert(!memcmp(&saved,&original,sizeof original));
    puts("IP and AP confirmation, timeout, duplicate suppression, credential update, reboot and write failure recovery OK.");
    for(unsigned n=3;n<=9;++n)manual(fake(n));
    reset();assert(saved.valid()&&saved.count==5);
    for(unsigned i=0;i<5;++i)assert(saved.entries[i].name[0]==fake(9-i).name[0]);
    autoConnect(0);assert(!strcmp(target,fake(9).name));
    drop();autoConnect(second);assert(retry.index==1&&!retry.waiting);
    autoConnect(second+499999);assert(!retry.waiting);
    autoConnect(second+500000);assert(retry.waiting&&!strcmp(target,fake(8).name));
    join(fake(8));autoConnect(2*second);
    assert(online()&&saved.entries[0].name[0]==fake(8).name[0]&&retry.index==0);
    reset();autoConnect(0);assert(!strcmp(target,fake(8).name));
    autoConnect(22*second-1);assert(retry.waiting);
    autoConnect(22*second);assert(!retry.waiting&&retry.index==1);
    puts("Five-entry LRU, exact 32-byte names, fallback, recency after reboot and DHCP timeout OK.");
    reset();
    unsigned oldWrites=sets;
    int64_t now=0;result=-1;
    unsigned delays[]={5,10,20,40,60,60};
    for(unsigned wait:delays){
        for(unsigned i=0;i<5;++i){
            autoConnect(now);
            assert(!online()&&!retry.waiting&&!strcmp(target,saved.entries[i].name));
            assert(retry.at-now==(i<4?second/2:wait*second));
            auto n=connects;
            autoConnect(retry.at-1);assert(connects==n);
            now=retry.at;
        }
    }
    assert(sets==oldWrites);
    result=0;
    stopRadio();startRadio();
    dropAtCommit=true;manual(fake(0));dropAtCommit=false;
    assert(!online());autoConnect(0);assert(retry.waiting);
    join(fake(0));autoConnect(1);assert(online());
    puts("Full-round backoff, late disconnect during commit and subsequent recovery OK.");
    standbyCycle();
}
