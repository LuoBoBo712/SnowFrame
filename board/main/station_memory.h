#pragma once
#include "provision_portal.h"

namespace provision::station {
using portal::Profile;

// Small, versioned MRU list. Only the provisioning worker can modify it.
// One NVS value binds the order and all name/credential pairs together.
struct Book {
    static constexpr unsigned limit=5;
    uint8_t format=2, count=0;
    Profile entries[limit]{};

    bool valid() const {
        if(format!=2||!count||count>limit)return false;
        for(unsigned i=0;i<count;++i){
            if(!portal::valid(entries[i]))return false;
            for(unsigned j=0;j<i;++j)
                if(!strcmp(entries[i].name,entries[j].name))return false;
        }
        return true;
    }

    // Call only after the station has an IP on the requested SSID.
    // input may be an entry in this very book during automatic recovery.
    template<class Store>
    bool remember(const Profile& input, Store store){
        if(!portal::valid(input))return false;
        if(count&&!strcmp(input.name,entries[0].name)&&
           !strcmp(input.password,entries[0].password))return true;
        Book next;
        next.entries[next.count++]=input;
        for(unsigned i=0;i<count&&next.count<limit;++i){
            if(strcmp(input.name,entries[i].name))
                next.entries[next.count++]=entries[i];
        }
        bool ok=store(next);
        if(ok)*this=next;
        portal::wipe(&next,sizeof next);
        return ok;
    }
};
static_assert(sizeof(Book)==492);

// Never block the render task or poll for association in a tight loop.
// Try another profile after a definite failure. Back off after a full round.
struct Retry {
    static constexpr int64_t sec=1000000;
    int64_t at=0;
    unsigned index=0, seconds=5;
    bool waiting=false;

    void begin(int64_t now){waiting=true;at=now+22*sec;}
    void reject(int64_t now,unsigned count){
        waiting=false;
        if(++index<count){
            at=now+sec/2;
        }else{
            index=0;
            at=now+seconds*sec;
            seconds=seconds>=30?60:seconds*2;
        }
    }
};
}
