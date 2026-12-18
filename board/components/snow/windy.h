#pragma once
#include "forecast.h"
#include "cJSON.h"
#include <string.h>
namespace snow {
struct Place {double lat=30.2741,lon=120.1551;char city[32]={};};
inline const cJSON* get(const cJSON* j,const char* name){
    return cJSON_GetObjectItemCaseSensitive(j,name);
}
inline bool locationJson(const cJSON* j,Place& out){
    auto x=get(j,"latitude"),y=get(j,"longitude"),name=get(j,"city");
    if(!cJSON_IsTrue(get(j,"success")) || !cJSON_IsNumber(x)||!cJSON_IsNumber(y)||
        !cJSON_IsString(name)||!(x->valuedouble>=-90&&x->valuedouble<=90&&y->valuedouble>=-180&&y->valuedouble<=180))return false;
    Place result;
    result.lat=x->valuedouble;result.lon=y->valuedouble;
    auto s=name->valuestring;
    if(strcmp(s,"Hangzhou")!=0){
        int i=0;
        for(;*s&&i<17;s++)if((*s>='a'&&*s<='z')||(*s>='A'&&*s<='Z')||*s==' '||*s=='-')result.city[i++]=*s;
        if(!i)strcpy(result.city,"当地");
    }
    out=result;return true;
}
inline bool windyJson(const cJSON *j,long long now,Weather &w){
    auto ts=get(j,"ts"),temperature=get(j,"temp-surface"),units=get(j,"units");
    if(!cJSON_IsArray(ts)||!cJSON_IsArray(temperature)||!cJSON_IsObject(units))return false;
    int index=-1,n=0;
    double best=10800001,valid=0;
    auto t=ts->child;auto value=temperature->child;
    for(;t&&value;t=t->next,value=value->next,++n){
        if(!cJSON_IsNumber(t)||!cJSON_IsNumber(value))continue;
        double d=__builtin_fabs(t->valuedouble-1000.*now);
        if(d<best){best=d;index=n;valid=t->valuedouble;}
    }
    if(index<0)return false;
    auto unit=[&](const char* k,const char* u){auto e=get(units,k);return cJSON_IsString(e)&&!strcmp(e->valuestring,u);};
    auto read=[&](const char* k){
        auto item=cJSON_GetArrayItem(get(j,k),index);
        return cJSON_IsNumber(item)?float(item->valuedouble):-999.f;
    };
    auto pct=[&](const char* k){
        float v=read(k);if(v<0||v>100)return -999.f;
        return unit(k,"%")?v:v<=1?v*100:-999.f;
    };
    auto wind=[&](const char* k){return unit(k,"m*s-1")||unit(k,"m/s")?read(k):-999.f;};
    const char* temp="temp-surface";
    float c=read(temp);
    if(unit(temp,"K"))c-=273.15f;
    else if(!unit(temp,"C")&&!unit(temp,"degC")&&!unit(temp,"°C"))return false;
    float clouds=pct("lclouds-surface"),mid=pct("mclouds-surface"),hi=pct("hclouds-surface");
    if(mid>clouds)clouds=mid;
    if(hi>clouds)clouds=hi;
    auto warning=get(j,"warning");
    bool trial=warning&&!cJSON_IsFalse(warning)&&!cJSON_IsNull(warning);
    float type=read("ptype-surface");
    return forecast(w,c,pct("rh-surface"),wind("wind_u-surface"),wind("wind_v-surface"),
                    type>=0&&type<=7?int(type):-1,clouds,int((static_cast<long long>(valid)/60000+480)%1440),trial);
}
}
