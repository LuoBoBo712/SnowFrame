#include "solar.h"
#include <cstdio>
int main(){
 using namespace snow;
 setSite(true);
 const int days[]={20809,20900,20990};
 const float incl[]={-10,-4.5f,0.f,1.5f,4.f,9.f,20.f};
 for(int day:days){
   auto ev=events(day);
   for(int key=0;key<=16;key++){
     bool pm=key>8;
     int i=pm?16-key:key,sec=ev.noon;
     if(i<7)sec=int(crossing(day,pm,incl[i])+.5);
     if(i==7)sec=(int(crossing(day,pm,20.)+.5)+ev.noon)/2;
     auto s=sunAt(day,sec);
     std::printf("%d %.9f %.9f %.9f\n",sec,s.az,s.el,ridge(s.az)-.507);
   }
 }
}
