// Host-only checks. Link board/components/snow/frame.cpp and pass -O2 -UNDEBUG.
#include "../board/main/rotation.h"
#include "../board/main/sensors.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>
#ifdef NDEBUG
#error "Assertions must be enabled for the gravity tests"
#endif

namespace {
using board::rotation::Gravity;
using board::RestFit;
using Phase=RestFit::Phase;
using snow::Motion;
using snow::Sample;
using snow::View;
constexpr float dt=.01f, deg=.017453292519943295f;
constexpr float gx=-1.56f,gy=4.12f,gz=-.365f;

// q is a clockwise turn of the *image* relative to the native panel.
// The four independent screen-up directions come from the board sample.
struct Axis {float x,y;};
constexpr Axis upwards[]={{0,1},{1,0},{0,-1},{-1,0}};
constexpr Axis rightwards[]={{1,0},{0,-1},{-1,0},{0,1}};

// Generate measurements directly in the raw chip frame. The gyro's fixed
// sensor bias must not rotate when the logical axes change.
Sample raw(int q,float pitch=0,float roll=0,float pitchRate=0,float rollRate=0){
    auto u=upwards[q],r=rightwards[q];
    float p=pitch*deg,b=roll*deg;
    float x=sinf(b), y=cosf(p)*cosf(b), z=sinf(p)*cosf(b);
    float w=-pitchRate,v=-rollRate*sinf(p);
    return {r.x*x+u.x*y,r.y*x+u.y*y,z,
            gx+r.x*w+u.x*v,gy+r.y*w+u.y*v,gz+rollRate*cosf(p)};
}
int feed(Gravity& g,Sample s,int ticks,bool allowed=true,float interval=dt){
    int changes=0;
    for(int n=0;n<ticks;n++){
        int old=g.q;
        bool changed=g.update(s.ax,s.ay,s.az,interval,allowed);
        assert(g.q>=0 && g.q<=3 && (changed==(g.q!=old)));
        if(changed)++changes;
    }
    return changes;
}
void deskAndCardinals(){
    Gravity g;
    const Sample desk={.410f,.074f,.956f,gx,gy,gz};
    assert(feed(g,desk,600)==0 && g.q==0);
    for(int q:{1,2,3,0,2,0,3,1}){
        assert(feed(g,raw(q),25)==0);
        assert(feed(g,raw(q),65)==1 && g.q==q);
        assert(feed(g,raw(q),240)==0);
        assert(feed(g,desk,350)==0 && g.q==q);
        assert(feed(g,{0,0,1,0,0,0},150)==0 && g.q==q);
        assert(feed(g,{0,0,-1,0,0,0},150)==0 && g.q==q);
    }
}
void ambiguityAndMotion(){
    Gravity g;
    for(int q:{0,1,2,3}){
        int old=g.q;
        // At an oblique viewing angle, a clearly dominant side still wins.
        assert(feed(g,raw(q,46,13),120)==(old!=q));
        assert(g.q==q);
        for(int i=0;i<400;i++){
            float jitter=(i&1)?2.0f:-2.0f;
            assert(!feed(g,raw(q,0,45+jitter),1));
        }
        assert(g.q==q);
        assert(!feed(g,raw(q),100));
        // Alternating directions, shocks, and brief swings must not latch.
        for(int i=0;i<24;i++){
            assert(!feed(g,raw((q+1)%4),9));
            assert(!feed(g,raw((q+3)%4),9));
            assert(!feed(g,{2.f,-1.2f,.08f,0,0,0},2));
            assert(!feed(g,raw(q),14));
        }
        assert(!feed(g,raw((q+1)%4,64),120) && g.q==q);
        assert(!feed(g,raw(q,32,-10),120));
    }
}
void touchAndInvalid(){
    Gravity g;
    const auto left=raw(3);
    assert(!feed(g,left,23));
    assert(!feed(g,left,175,false));
    assert(!feed(g,left,24) && g.q==0);
    assert(feed(g,left,30)==1 && g.q==3);
    // A disabled observation interrupts, even if it lasts just one sample.
    assert(!feed(g,raw(1),120,false));
    assert(!feed(g,raw(1),24));
    assert(!feed(g,raw(1),1,false));
    assert(!feed(g,raw(1),24));
    assert(feed(g,raw(1),25)==1 && g.q==1);
    const float nan=std::numeric_limits<float>::quiet_NaN();
    const float inf=std::numeric_limits<float>::infinity();
    for(int i=0;i<8;i++){
        int q=(g.q+1)%4;
        auto s=raw(q);
        assert(!feed(g,s,23));
        float period=dt;
        auto bad=s;
        switch(i){
            case 0:bad.ax=nan;break;
            case 1:bad.ay=inf;break;
            case 2:bad.az=-inf;break;
            case 3:bad={};break;
            case 4:period=0;break;
            case 5:period=-dt;break;
            case 6:period=.12f;break;
            default:period=nan;break;
        }
        assert(!feed(g,bad,1,true,period));
        assert(!feed(g,s,23) && g.q!=q);
        assert(feed(g,s,25)==1 && g.q==q);
    }
    Gravity slow;
    assert(!feed(slow,raw(2),12,true,.02f));
    assert(feed(slow,raw(2),12,true,.02f)==1 && slow.q==2);
}

View hold(RestFit& fit,Motion& motion,Sample s,int n){
    View v{};
    for(int i=0;i<n;i++){
        v=fit.feed(motion,s,dt);
        assert(motion.ready() && std::isfinite(v.x) && std::isfinite(v.y));
    }
    return v;
}
void centered(View v){assert(fabsf(v.x)<.005f && fabsf(v.y)<.005f);}
void biasOK(const RestFit& fit){
    assert(fabsf(fit.mean.gx-gx)<.0001f && fabsf(fit.mean.gy-gy)<.0001f &&
           fabsf(fit.mean.gz-gz)<.0001f);
}
void testTurn(int sign,bool vertical,float neutral){
    Motion motion;
    RestFit fit;
    for(int i=0;i<125;i++)fit.feed(motion,raw(0,neutral),dt);
    assert(motion.ready() && fit.mount.turn==0);
    biasOK(fit);
    float initial=0;
    for(int q:{0,1,2,3,0,3,2,1}){
        auto base=raw(q,neutral);
        // Switching on a nonzero instantaneous rate must retain the original bias.
        auto atTurn=base;atTurn.gz+=6;
        fit.turnTo(motion,q,atTurn);
        assert(motion.ready() && fit.mount.turn==q);
        biasOK(fit);
        centered(hold(fit,motion,base,245));
        auto cal=fit.correct(base);
        assert(fabsf(cal.gx)+fabsf(cal.gy)+fabsf(cal.gz)<.001f);
        float pitch=vertical?sign*9.f:0.f,roll=vertical?0.f:sign*9.f;
        constexpr int ticks=45;
        for(int i=1;i<=ticks;i++){
            float t=float(i)/ticks;
            auto s=raw(q,neutral+pitch*t,roll*t,pitch/(dt*ticks),roll/(dt*ticks));
            auto v=hold(fit,motion,s,1);
            if(i==20)assert((vertical?v.y:v.x)*sign>.13f);
        }
        auto end=raw(q,neutral+pitch,roll);
        View v=hold(fit,motion,end,18);
        assert(fit.phase==Phase::Follow);
        float travel=sign*(vertical?v.y:v.x);
        assert(travel>.43f && travel<.80f);
        assert(fabsf(vertical?v.x:v.y)<.015f);
        if(!initial)initial=travel;
        assert(fabsf(initial-travel)<.008f);
        auto first=hold(fit,motion,end,4); // 220 ms from the final motion sample
        assert(fit.phase==Phase::Returning);
        assert(sign*(vertical?first.y:first.x)<travel);
        auto mid=hold(fit,motion,end,53);
        float part=sign*(vertical?mid.y:mid.x);
        assert(part>.02f && part<travel-.02f);
        assert(fit.phase==Phase::Returning);
        hold(fit,motion,end,86);
        assert(fit.phase==Phase::Returning);
        centered(hold(fit,motion,end,6));
        assert(fit.phase==Phase::Centered);
        biasOK(fit);
    }
}
}
int main(){
    deskAndCardinals();
    ambiguityAndMotion();
    touchAndInvalid();
    for(int sign:{-1,1})for(float tilt:{0.f,30.f}){
        testTurn(sign,true,tilt);
        testTurn(sign,false,tilt);
    }
    puts("PASS: desk, four directions, diagonals, shake, touch hold, invalid input recovery, 64 signed motion and recenter sequences");
}
