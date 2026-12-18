#pragma once
#include "frame.h"
#include <stdint.h>
namespace board {
inline int bcd(unsigned v){return (v/10)*16+v%10;}
inline int dec(unsigned v){return v%16>9?-1:int((v>>4)*10+v%16);}
inline bool leap(int y){return (y%4==0 && y%100!=0)||y%400==0;}
inline int monthDays(int y,int m){
    const int lens[]={31,28,31,30,31,30,31,31,30,31,30,31};
    return lens[m-1]+(m==2&&leap(y));
}
// PCF85063: use UTC, 24-hour mode. Do not trust oscillator stop or malformed BCD.
inline long long decodeRtc(const uint8_t *p){
    if(p[0]&128)return -1;
    const int sec=dec(p[0]),min=dec(p[1]),hr=dec(p[2]),d=dec(p[3]),m=dec(p[5]),y=2000+dec(p[6]);
    if(y<2020||y>2099||m<1||m>12||d<1||d>monthDays(y,m)||p[4]>6||
       sec<0||sec>59||min<0||min>59||hr<0||hr>23)return -1;
    int days=d-1;
    for(int k=1970;k<y;++k)days+=365+leap(k);
    for(int k=1;k<m;++k)days+=monthDays(y,k);
    return days*86400LL+hr*3600+min*60+sec;
}
struct Mount {
    // Pick the upward in-plane axis once. Apply the same proper rotation to gyro.
    int turn=-1;
    void reset(){turn=-1;}
    snow::Sample align(snow::Sample a){
        if(turn<0){
            const float x=__builtin_fabsf(a.ax),y=__builtin_fabsf(a.ay),z=__builtin_fabsf(a.az);
            if(y>=x && y>=z)turn=a.ay>0?0:2;
            else if(x>=z)turn=a.ax>0?1:3;
            else turn=a.az>0?4:5;
        }
        switch(turn){
        case 1:return {-a.ay,a.ax,a.az,-a.gy,a.gx,a.gz};
        case 2:return {-a.ax,-a.ay,a.az,-a.gx,-a.gy,a.gz};
        case 3:return {a.ay,-a.ax,a.az,a.gy,-a.gx,a.gz};
        case 4:return {a.ax,a.az,-a.ay,a.gx,a.gz,-a.gy};
        case 5:return {a.ax,-a.az,a.ay,a.gx,-a.gz,a.gy};
        default:return a;
        }
    }
};
// Fit a still window in sensor coordinates before locking the mount.
// Gyro DC bias is measured here, not used as a stationarity test.
struct RestFit {
    Mount mount{};
    snow::Sample mean{},up{};
    int n=0;
    float aVar=0,gVar=0,scale=1,invYZ=1;
    void reset(){*this=RestFit{};}
    static float push(float& avg,float v,float inv){
        float delta=v-avg;
        avg+=delta*inv;
        return delta*(v-avg);
    }
    bool observe(snow::Sample s,float dt){
        float mag=s.ax*s.ax+s.ay*s.ay+s.az*s.az;
        if(!(dt>0 && dt<=.05f && mag>=.64f && mag<=1.44f &&
             __builtin_fabsf(s.gx)<=15 && __builtin_fabsf(s.gy)<=15 && __builtin_fabsf(s.gz)<=15)){
            reset();return false;
        }
        float inv=1.f/++n;
        aVar+=push(mean.ax,s.ax,inv)+push(mean.ay,s.ay,inv)+push(mean.az,s.az,inv);
        gVar+=push(mean.gx,s.gx,inv)+push(mean.gy,s.gy,inv)+push(mean.gz,s.gz,inv);
        // Reject motion as soon as accumulated energy exceeds the budget.
        constexpr int samples=90;
        if(aVar>samples*.013f*.013f || gVar>samples*.85f*.85f){
            reset();return false;
        }
        if(n<samples)return false;
        setUp(mean);
        return true;
    }
    void setUp(snow::Sample neutral){
        up=mount.align(neutral);
        scale=1.f/__builtin_sqrtf(up.ax*up.ax+up.ay*up.ay+up.az*up.az);
        up.ax*=scale; up.ay*=scale; up.az*=scale;
        float yz=up.ay*up.ay+up.az*up.az;
        invYZ=yz>.0001f ? 1.f/__builtin_sqrtf(yz) : 0.f;
    }
    // Fix the pitch axis to the projection of screen-right onto the plane
    // tangent to gravity. The same basis is used for both IMU vectors.
    void rotate(float& x,float& y,float& z) const {
        float along=up.ax*x+up.ay*y+up.az*z;
        if(!invYZ){
            // At a full side tilt, screen-right is parallel to gravity.
            // Use the other two axes for a finite, orthogonal projection.
            float sign=up.ax<0?-1.f:1.f;
            float norm=__builtin_sqrtf(up.ax*up.ax+up.ay*up.ay);
            float a=(x*up.ay-y*up.ax)/norm;
            z=(z-up.az*along)/norm;
            x=a*sign;z*=sign;y=along;
            return;
        }
        x=(x-up.ax*along)*invYZ;
        z=(up.ay*z-up.az*y)*invYZ;
        y=along;
    }
    snow::Sample correct(snow::Sample s){
        s=mount.align(s);
        s.ax*=scale;s.ay*=scale;s.az*=scale;
        s.gx-=up.gx;s.gy-=up.gy;s.gz-=up.gz;
        rotate(s.ax,s.ay,s.az);
        rotate(s.gx,s.gy,s.gz);
        return s;
    }
    static void start(snow::Motion& motion){
        // The stationary mean in the newly fitted frame is unit Y.
        motion.reset();
        for(int i=0;i<100;++i)motion.update({0,1,0,0,0,0},.01f);
    }
    // Look at the last 200 ms of physical motion, not the delayed screen
    // position. A small oscillation can have a high instantaneous gyro rate.
    static constexpr float settle=.20f, duration=1.45f;
    enum class Phase { Follow, Returning, Centered };
    Phase phase=Phase::Centered;
    float elapsed=0;
    snow::Sample candidate{},smoothed{};
    snow::View offset{},from{},output{};
    static float clamp(float x){return x>1?1:x< -1?-1:x;}
    static float delta2(snow::Sample a,snow::Sample b){
        float x=a.ax-b.ax,y=a.ay-b.ay,z=a.az-b.az;
        return x*x+y*y+z*z;
    }
    static void blend(snow::Sample& v,snow::Sample s,float k){
        v.ax+=(s.ax-v.ax)*k;v.ay+=(s.ay-v.ay)*k;v.az+=(s.az-v.az)*k;
    }
    struct Step {float dt,x,y,z,ax,ay,az;};
    static constexpr int capacity=32;
    Step window[capacity]{};
    int head=0,used=0;
    // Integrate backwards from the newest sample. Compare the furthest
    // excursion and total path, so a sustained small turn remains visible.
    bool atRest(snow::Sample raw,snow::Sample s,float dt,bool& deliberate){
        window[head]={dt,s.gx,s.gy,s.gz,raw.ax,raw.ay,raw.az};
        head=(head+1)%capacity;
        if(used<capacity)++used;
        float span=0,path=0,x=0,y=0,z=0,far2=0;
        bool strong=false;
        float ax=0,ay=0,az=0;
        for(int i=1;i<=used && span<settle-1.e-6f;++i){
            const auto& e=window[(head+capacity-i)%capacity];
            float t=e.dt<settle-span?e.dt:settle-span;
            span+=t;
            ax+=e.ax*t;ay+=e.ay*t;az+=e.az*t;
            x+=e.x*t;y+=e.y*t;z+=e.z*t;
            float speed2=e.x*e.x+e.y*e.y+e.z*e.z;
            // A small reversal must not cancel the last samples of a real
            // swing. Preserve the full stop interval at high angular rates.
            if(speed2>18.f*18.f)strong=true;
            path+=t*__builtin_sqrtf(speed2);
            float d=x*x+y*y+z*z;
            if(d>far2)far2=d;
        }
        const float net2=x*x+y*y+z*z;
        const bool full=span>=settle-1.e-6f;
        const bool directed=net2>.12f*.12f && net2>path*path*.36f;
        // The wider wake-up threshold prevents tiny alternating movements
        // from interrupting an ongoing return. Allow a deliberate reversal.
        deliberate=far2>.55f*.55f || (full && directed && net2>.24f*.24f);
        if(!full || strong || directed || far2>.50f*.50f)return false;
        candidate.ax=ax/span;candidate.ay=ay/span;candidate.az=az/span;
        return true;
    }
    // Capture the actual in-flight screen pose. A rapid turn can outrun
    // the renderer's travel limit and the queued target must be discarded.
    void anchor(snow::Motion& motion,const snow::View* displayed){
        mean.ax=candidate.ax;mean.ay=candidate.ay;mean.az=candidate.az;
        setUp(mean);
        start(motion);
        smoothed=mean;
        from=offset=displayed?*displayed:output;
        elapsed=0;
        head=used=0;
        phase=Phase::Returning;
    }
    // Reorient without changing gyro bias.
    void turnTo(snow::Motion& motion,int q,snow::Sample raw){
        mount.turn=q;
        if(!motion.ready())return;
        mean.ax=raw.ax;mean.ay=raw.ay;mean.az=raw.az;
        setUp(mean);
        start(motion);
        phase=Phase::Centered;
        elapsed=0;
        head=used=0;
        smoothed=candidate=mean;
        output=from=offset={};
    }
    snow::View feed(snow::Motion& motion,snow::Sample raw,float dt,
                    const snow::View* displayed=nullptr){
        if(!motion.ready()){
            if(!observe(raw,dt))return {};
            start(motion);
            smoothed=mean;
            return {};
        }
        if(!(dt>0 && dt<=.05f)){used=0;return output;}
        auto s=correct(raw);
        const float mag=s.ax*s.ax+s.ay*s.ay+s.az*s.az;
        const float g2=s.gx*s.gx+s.gy*s.gy+s.gz*s.gz;
        if(!(mag<100 && g2<16000000)){used=0;return output;}
        auto view=motion.update(s,dt);
        blend(smoothed,raw,dt/(dt+.040f));
        bool deliberate=false;
        bool stable=atRest(raw,s,dt,deliberate);
        if(mag<.81f||mag>1.21f){
            used=0;
            stable=false;
        }
        if(phase!=Phase::Follow){
            if(deliberate || delta2(smoothed,mean)*scale*scale>.00013f){
                phase=Phase::Follow;
                stable=false;
            }else if(phase==Phase::Centered)return output={};
        }
        if(phase==Phase::Follow){
            output={clamp(view.x+offset.x),clamp(view.y+offset.y)};
            if(!stable)return output;
            anchor(motion,displayed);
        }
        // Nonzero initial velocity, easing to rest without a second delay.
        elapsed+=dt;
        if(elapsed>=duration){
            phase=Phase::Centered;
            offset={};
            return output={};
        }
        float t=1-elapsed/duration;
        return output=offset={from.x*t*t,from.y*t*t};
    }
};
inline bool point(const uint8_t *buf,int& x,int& y){
    if(buf[6]!=0xab||(buf[5]&127)!=1||(buf[0]&15)!=6)return false;
    x=479-int((buf[2]<<4)|(buf[3]&15));
    y=(buf[1]<<4)|(buf[3]>>4);
    return x>=0&&x<480&&y>=0&&y<480;
}
}
