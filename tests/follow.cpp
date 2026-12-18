#include "../board/main/follow.h"
#include <cassert>
#include <cstdio>
#include <cmath>
int main(){
    snow::View pose{},last{};
    float maxStep=0,oldStep=0;
    int clipped=0, cols[480]{};
    for(int strip=0;strip<24;++strip){
        int x=board::startColumn(strip,20);
        for(int i=x;i<x+20;i++){assert(i>=0 && i<480);cols[i]++;}
    }
    for(int c:cols)assert(c==1);
    for(int i=0;i<1000;i++){
        float t=i/30.f;
        snow::View target={sinf(12.56637f*t),sinf(9.42477f*t)};
        auto p=board::advance(pose,target);
        maxStep=fmaxf(maxStep,hypotf(pose.x-p.x,pose.y-p.y));
        oldStep=fmaxf(oldStep,hypotf(target.x-last.x,target.y-last.y));
        if(p.x!=target.x||p.y!=target.y)clipped++;
        assert(maxStep<2.501f/34.f);
        pose=p;last=target;
    }
    for(int i=0;i<55;i++)pose=board::advance(pose,{-1,1});
    assert(pose.x==-1 && pose.y==1);
    for(int i=0;i<=200;i++){
        snow::View target={i*.01f-1,1-i*.01f};
        pose=board::advance(pose,target);
        assert(pose.x==target.x && pose.y==target.y);
    }
    printf("pitch/roll 1.5/2 Hz, peak travel %.2f -> %.2f px/frame (before rounding), %d limited. Full range, slow follow and all 480 columns verified.\n",34*oldStep,34*maxStep,clipped);
}
