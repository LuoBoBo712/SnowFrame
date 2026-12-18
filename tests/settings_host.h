#pragma once
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <stdint.h>
#include <cstdio>
#include <cstring>
#include <cassert>
constexpr int NVS_READONLY=0,NVS_READWRITE=1,ESP_OK=0;
using nvs_handle_t=int;
inline int64_t nowUs=0;
inline int64_t esp_timer_get_time(){return nowUs;}
inline int writes=0;
inline uint16_t setting=0;
inline bool failWrite=false;
inline int nvs_open(const char* area,int mode,int* handle){
    assert(!std::strcmp(area,"snow"));*handle=mode;return 0;
}
inline int nvs_get_u16(int h,const char* key,uint16_t *p){
    assert(h==0 && !std::strcmp(key,"display"));
    *p=setting;return writes?0:1;
}
inline int nvs_set_u16(int h,const char* key,uint16_t v){
    assert(h==1 && !std::strcmp(key,"display"));
    if(failWrite)return 1;
    ++writes;setting=v;return 0;
}
inline int nvs_commit(int){return 0;}
inline void nvs_close(int){}
namespace provision {
struct Status {bool active,connected,synced;char ap[33],code[17];int seconds;};
inline Status s{};
inline int toggles=0;
inline void toggle(){
    ++toggles;s.active=!s.active;
    if(s.active){
        std::strcpy(s.ap,"Gongga-Setup");
        std::memset(s.code,'0',10);s.code[10]=0;
        s.seconds=299;
    }
}
inline Status status(){return s;}
}
