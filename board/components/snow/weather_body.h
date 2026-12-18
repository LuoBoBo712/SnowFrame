#pragma once
#include "meteo.h"
namespace snow {
// Only accept shallow, complete JSON objects. Limit nesting before cJSON
// recursion, including on the local serial input. No data is logged.
inline cJSON* parseWeatherBody(const char* input,int length,int maxDepth){
    if(!input||length<2||input[0]!='{'||input[length]!=0)return nullptr;
    int level=0;
    bool str=false,escape=false;
    for(int i=0;i<length;++i){
        const char c=input[i];
        if(!c)return nullptr;
        if(str){
            if(escape)escape=false;
            else if(c=='\\')escape=true;
            else if(c=='"')str=false;
        }else if(c=='"')str=true;
        else if(c=='{'||c=='['){if(++level>maxDepth)return nullptr;}
        else if(c=='}'||c==']'){if(--level<0)return nullptr;}
    }
    return level==0&&!str?cJSON_ParseWithLengthOpts(input,length+1,nullptr,true):nullptr;
}
inline bool hangzhouSnapshot(const char* input,int length,long long now,Weather& out,long long& valid){
    if(length<2||length>768)return false;
    auto j=parseWeatherBody(input,length,2);
    auto x=get(j,"latitude"),y=get(j,"longitude");
    Weather w{};
    bool ok=cJSON_IsNumber(x)&&cJSON_IsNumber(y)&&
        __builtin_fabs(x->valuedouble-30.2741)<0.3 &&
        __builtin_fabs(y->valuedouble-120.1551)<0.3 && meteoJson(j,now,w);
    if(ok){
        valid=static_cast<long long>(get(get(j,"current"),"time")->valuedouble);
        w.feed=Feed::Cached;w.fallback=true;
        out=w;
    }
    cJSON_Delete(j);
    return ok;
}
}
