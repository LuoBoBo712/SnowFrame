#pragma once
#include "horizon.h"
#include "namcha_horizon.h"
#include "meili_horizon.h"
#include "../../main/everest_meta.h"
#ifdef __wasm__
extern "C" {
__attribute__((import_module("env"),import_name("sin"))) double fsin(double);
__attribute__((import_module("env"),import_name("atan2"))) double fatan2(double,double);
}
#else
#include <math.h>
inline double fsin(double x){return sin(x);}
inline double fatan2(double y,double x){return atan2(y,x);}
#endif
namespace snow {
// Gregorian local standard date, days since 1970-01-01. Fractional offsets
// (e.g. Nepal +5:45) are in hours east of UTC. No daylight-saving shift.
inline double utcOffset=8.;
inline int worldScene=0;
inline const unsigned char *worldPack=nullptr;
inline const WorldMeta* currentWorld=nullptr;
inline const short *worldHorizon=nullptr;
// Use only for the local solar day, never the panel clock. Calendar days
// may wrap in either direction for the UTC-9 .. UTC+12 range.
inline void siteTime(int& day,int& sec){
    if(!currentWorld)return;
    sec+=currentWorld->offsetSeconds-8*3600;
    if(sec<0){sec+=86400;--day;}
    else if(sec>=86400){sec-=86400;++day;}
}
// Azimuth clockwise from geographic north. Declination and equation of time
// use NOAA/Meeus equations evaluated at the UTC instant, not a fixed ordinal day.
constexpr double rad=.017453292519943295;
inline bool isNamcha=false,isMeili=false,isEverest=false;
inline unsigned siteIndex(){return isEverest?unsigned(worldScene):isNamcha?2:isMeili?1:0;}
// Only the pictured Namcha day is fixed. Do not change the device calendar,
// panel date, forecast time, or the solar calculations for other peaks.
constexpr int namchaSpringDay=20900; // 2027-03-23, the Suosong Lights spring bake
inline int lightDay(int calendarDay){return isNamcha?namchaSpringDay:calendarDay;}
inline bool animateSun=false;
inline double lat=29.59521,lon=101.87889;
// Set only from the render owner, with both workers drained.
// Local time is converted to UTC only for the astronomical calculations.
inline void setSite(bool namcha,bool meili=false,int scene=0,const unsigned char* pack=nullptr){
    const bool everest=scene>=4&&scene<32&&pack;
    worldScene=everest?scene:0;
    worldPack=everest?pack:nullptr;
    currentWorld=everest?&worlds[scene-4]:nullptr;
    worldHorizon=everest?reinterpret_cast<const short*>(pack+currentWorld->horizon):nullptr;
    utcOffset=everest?currentWorld->offsetSeconds/3600.:8.;
    isEverest=everest;
    isMeili=meili;
    isNamcha=namcha;
    lat=everest?currentWorld->latitude:namcha?29.630833333:meili?28.438333333333333:29.59521;
    lon=everest?currentWorld->longitude:namcha?95.058611111:meili?98.6825:101.87889;
}
constexpr int defaultDay=20802; // 2026-12-15
constexpr int demoSecond=17*3600+33*60; // local alpenglow, before RTC or SNTP is valid
inline double sd(double x){return fsin(x*rad);}
inline double cd(double x){return sd(x+90);}
struct Sun { double az,el,hour,sinDec; };
inline Sun sunAt(int day,double sec){
    const double t=(day-10957.5+sec/86400.-utcOffset/24.)/36525.;
    double l=280.46646+t*(36000.76983+.0003032*t);
    double m=357.52911+t*(35999.05029-.0001537*t);
    double e=.016708634-t*(.000042037+.0000001267*t);
    double c=sd(m)*(1.914602-t*(.004817+.000014*t))+sd(2*m)*(.019993-.000101*t)+.000289*sd(3*m);
    double omega=125.04-1934.136*t;
    double lambda=l+c-.00569-.00478*sd(omega);
    double ob=23+(26+(21.448-t*(46.815+t*(.00059-.001813*t)))/60)/60+.00256*cd(omega);
    double dec=sd(ob)*sd(lambda),cosDec=__builtin_sqrt(1-dec*dec);
    double y=sd(ob/2)/cd(ob/2); y*=y;
    double eq=(y*sd(2*l)-2*e*sd(m)+4*e*y*sd(m)*cd(2*l)-.5*y*y*sd(4*l)-1.25*e*e*sd(2*m))/rad;
    double ha=sec/240.+lon-180.-15.*utcOffset+eq;
    double east=-cosDec*sd(ha),north=cd(lat)*dec-sd(lat)*cosDec*cd(ha);
    double up=sd(lat)*dec+cd(lat)*cosDec*cd(ha);
    double az=fatan2(east,north)/rad;
    return {az<0?az+360:az,fatan2(up,__builtin_sqrt(east*east+north*north))/rad,ha,dec};
}
inline double ridge(double az){
    double f=az*4;int i=int(f);f-=i;
    const auto* h=isEverest?worldHorizon:isNamcha?namchaHorizon100:isMeili?meiliHorizon100:horizon100;
    return .01*((1-f)*h[i%1440]+f*h[(i+1)%1440]);
}
// Standard upper limb contact at -0.833 degrees. For the elevated summit,
// model the upper limb plus an estimated 0.24 deg of refraction at low pressure.
inline double solarNoon(int day){
    // Solve on the continuous (unwrapped) hour angle. Do not assume noon
    // falls on the same side of 12:00 in every time zone.
    double t=43200.+240.*(15.*utcOffset-lon);
    for(int i=0;i<3;i++)t-=240.*sunAt(day,t).hour;
    return t;
}
// Keep 1.5 degrees and the low rim-light keys fixed. When the winter
// sun stays below 20 degrees, shrink only the upper range, leaving time
// for the two noon samples. Use the same mapping when baking the keys.
inline double upperLightLevel(double maxElevation){
    const double target=maxElevation*.94;
    return target>=20.?20.:target<1.6?1.6:target;
}
inline double keyElevation(int day,double el){
    if(el<=1.5)return el;
    const double top=upperLightLevel(sunAt(day,solarNoon(day)).el);
    return 1.5+(el-1.5)*(top-1.5)/18.5;
}
inline double civilSecond(double t){
    return t<0?0:t>86399?86399:t;
}
inline double crossing(int day,bool west,double elevation,bool terrain=false){
    // Each half runs from upper to lower culmination, even across midnight.
    // Unreachable high targets collapse to noon. Clip events only after
    // solving, so a late sunset does not land on the following morning.
    const double noon=solarNoon(day);
    double a=west?noon:noon-43200.,b=west?noon+43200.:noon;
    for(int k=0;k<18;k++){
        double mid=(a+b)*.5;
        Sun sun=sunAt(day,mid);
        double threshold=terrain?ridge(sun.az)-.507:elevation;
        if((sun.el<threshold)!=west)a=mid;else b=mid;
    }
    return civilSecond((a+b)*.5);
}
// One date/site cache for both normal operation and the accelerated day.
inline int firstContact(int day){
    static int cachedDay=-1,second=0;
    static unsigned site=0;
    if(cachedDay!=day || site!=siteIndex()){
        second=int(crossing(day,false,0,true)+.5);
        cachedDay=day;site=siteIndex();
    }
    return second;
}
inline unsigned dawnRose(int day,int second){
    // Keep afternoon and nighttime identical. The time-lapse establishes the
    // sequence only. These seconds relative to local first light are artistic.
    // At high latitudes the first contact can be before 03:00.
    int t=second-firstContact(day);
    if(t<=-2260 || t>=200)return 0;
    auto ease=[](float x){return x*x*(3-2*x);};
    if(t<=-1040)return unsigned(256*ease(float(t+2260)/1220)+.5f);
    // Leave a trace of scattered warmth through contact, then let the
    // local, directional illumination completely replace this component.
    if(t<=-110)return 44+unsigned(212*ease(float(-110-t)/930)+.5f);
    return unsigned(44*ease(float(200-t)/310)+.5f);
}
struct Events{int rise,set,first,last,morning,evening,noon;};
inline Events events(int day){
    day=lightDay(day);
    const double t=solarNoon(day);
    const int first=firstContact(day),last=int(crossing(day,true,0,true)+.5);
    int am=int(crossing(day,false,1.5)+.5),pm=int(crossing(day,true,1.5)+.5);
    if(isEverest){
        // The sun can still be behind a neighbouring peak at +1.5 degrees.
        // Keep each preview comfortably inside the local illumination interval.
        if(am<first+460)am=first+460;
        if(pm>last-460)pm=last-460;
        if(am>t)am=int(t);
        if(pm<t)pm=int(t+.5);
    }
    return {int(crossing(day,false,-.833)+.5),int(crossing(day,true,-.833)+.5),
            first,last,am,pm,int(t+.5)};
}
inline float sat(float t){return t<0?0:t>1?1:t;}
inline float ramp(float lo,float hi,float v){float t=sat((v-lo)/(hi-lo));return t*t*(3-2*t);}
struct LightPair{int from,to,weight;};
inline LightPair atmosphere(Sun sun){
    float el=float(sun.el);
    bool pm=sun.hour>0;
    if(el<=-10)return {0,0,0};
    if(el<-4.5f)return {0,pm?7:1,int(256*ramp(-10,-4.5f,el)+.5f)};
    if(el<1.5f)return {pm?7:1,pm?6:2,int(256*ramp(-4.5f,1.5f,el)+.5f)};
    // Preserve the original 44-degree time window whenever it fits.
    // Otherwise reach the same noon colour by shortening the window to the
    // actual upper-key crossing. Never jump between AM and PM at low noon.
    float top=20.f,span=44.f;
    const double base=sd(lat)*sun.sinDec;
    const double swing=cd(lat)*__builtin_sqrt(1.-sun.sinDec*sun.sinDec);
    if(base+swing*.7193398003386512<.3420201433256687){ // altitude at |HA|=44° <20°
        const double peak=base+swing;
        top=float(upperLightLevel(fatan2(peak,__builtin_sqrt(1.-peak*peak))/rad));
        const double value=(sd(top)-base)/swing;
        const double h=value>1?1:value< -1?-1:value;
        span=float(fatan2(__builtin_sqrt(1.-h*h),h)/rad);
        if(span>44.f)span=44.f;
    }
    if(el<top)return {pm?6:2,pm?5:3,int(256*ramp(1.5f,top,el)+.5f)};
    const float weight=span>0.f?ramp(0,span,span-__builtin_fabsf(float(sun.hour))):1.f;
    return {pm?5:3,4,int(256*weight+.5f)};
}
}
