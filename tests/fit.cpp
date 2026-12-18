#include "../board/main/sensors.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#ifdef NDEBUG
#error "Assertions must be enabled for the fit tests"
#endif
using snow::Motion;
using snow::Sample;
using snow::View;
using board::RestFit;
using Phase=RestFit::Phase;
constexpr float rad=.01745329252f,dt=.01f;
static Sample pose(float pitch,float roll=0){
    float a=pitch*rad,b=roll*rad;
    return {sinf(b),sinf(a)*cosf(b),cosf(a)*cosf(b),-1.6f,4.1f,-.4f};
}
static View hold(RestFit& fit,Motion& m,Sample s,int n=140){
    View v{};
    for(int i=0;i<n;i++)v=fit.feed(m,s,dt);
    return v;
}
// At 100 Hz feed both sensors in the board's original coordinates. With
// a=(sin r, sin p cos r, cos p cos r), da/dt = -omega cross a. Thus pitch
// about +X raises ay and lowers az, while upright roll about +Z raises ax.
static View sweep(RestFit& fit,Motion& m,float p,float r,float dp,float dr,int n=45){
    View v{};
    for(int i=1;i<=n;++i){
        float u=float(i)/n;
        auto s=pose(p+u*dp,r+u*dr);
        float mid=(p+dp*(i-.5f)/n)*rad;
        s.gx+=dp/(dt*n);
        s.gy-=dr*cosf(mid)/(dt*n);
        s.gz+=dr*sinf(mid)/(dt*n);
        v=fit.feed(m,s,dt);
        assert(m.ready() && std::isfinite(v.x) && std::isfinite(v.y));
    }
    return v;
}
static void centered(View v){
    assert(fabsf(v.x)<.005f && fabsf(v.y)<.005f);
}
static void signs(float tilt,float roll){
    for(int dir:{-1,1}){
        RestFit fit;
        Motion m;
        hold(fit,m,pose(tilt,roll));
        assert(m.ready());
        auto g=pose(tilt,roll);g.gx-=dir*1.f;
        auto a=fit.correct(g);
        assert(dir*a.gx<-.9f && fabsf(a.gz)<.001f);
        sweep(fit,m,tilt,roll,0,dir*9);
        auto x=hold(fit,m,pose(tilt,roll+dir*9),18);
        assert(x.x*dir>.42f && fabsf(x.y)<.005f);
        centered(hold(fit,m,pose(tilt,roll+dir*9),245));
        sweep(fit,m,tilt,roll+dir*9,-dir*9,0);
        auto y=hold(fit,m,pose(tilt-dir*9,roll+dir*9),18);
        assert(y.y*dir>.36f && fabsf(y.x)<.035f);
        centered(hold(fit,m,pose(tilt-dir*9,roll+dir*9),245));
    }
}
static void timedReturn(){
    RestFit fit;
    Motion m;
    hold(fit,m,pose(65));
    for(int cycle=0;cycle<3;++cycle){
        // Repeating a 10-degree gesture in the same direction must produce
        // the same travel relative to each new rest position.
        float p=65-cycle*10.f;
        sweep(fit,m,p,0,-10,0);
        auto s=pose(p-10);
        auto v=hold(fit,m,s,18);
        assert(fit.phase==Phase::Follow);
        float peak=v.y;
        assert(peak>.68f && peak<.74f);
        int start=0,firstStep=0,done=0;
        for(int i=19;i<=200;i++){
            auto old=v;
            v=fit.feed(m,s,dt);
            assert(m.ready() && fabsf(v.x)<.005f);
            assert(fabsf(v.y-old.y)<.04f && v.y>=-.005f);
            if(!start && fit.phase==Phase::Returning)start=i;
            if(!firstStep && v.y<old.y-.00003f)firstStep=i;
            if(start)assert(v.y<=old.y+.0001f && fit.phase!=Phase::Follow);
            if(!done && fit.phase==Phase::Centered)done=i;
            if(done){
                assert(fit.phase==Phase::Centered);
                centered(v);
            }
        }
        printf("same-direction %d: returning %.2fs, first step %.2fs, centered %.2fs\n",
               cycle+1,start*dt,firstStep*dt,done*dt);
        assert(start>=19 && start<=21 && firstStep>=start && firstStep<=start+1);
        assert(done-start>=144 && done-start<=146 && done>=163 && done<=167);
        centered(v);
        centered(hold(fit,m,s,200));
    }
}
static void fromDisplayed(){
    // A fast tilt has filled the target range while the displayed frame
    // lags behind. Start from that frame and discard the unshown motion.
    for(int sign:{-1,1}){
        RestFit fit;
        Motion m;
        hold(fit,m,pose(70));
        sweep(fit,m,70,0,-sign*15,0,10);
        const auto s=pose(70-sign*15);
        const View shown={0,sign*.33f};
        for(int i=1;i<=19;++i){
            auto target=fit.feed(m,s,dt,&shown);
            assert(fit.phase==Phase::Follow);
            if(i==19)assert(sign*target.y>.97f);
        }
        auto v=fit.feed(m,s,dt,&shown);
        assert(fit.phase==Phase::Returning);
        assert(sign*v.y>.31f && sign*v.y<sign*shown.y-.001f);
        for(int i=21;i<=167;++i){
            const auto last=v;
            v=fit.feed(m,s,dt,&last);
            assert(fabsf(v.x)<.005f && sign*v.y>=0 && sign*v.y<=sign*last.y);
        }
        assert(fit.phase==Phase::Centered);
        centered(v);
    }
}
static void interrupted(){
    RestFit fit;
    Motion m;
    hold(fit,m,pose(90));
    sweep(fit,m,90,0,0,12);
    auto v=hold(fit,m,pose(90,12),75);
    assert(fit.phase==Phase::Returning && v.x>.15f && v.x<.6f);
    const float mid=v.x;
    // Interrupt the return with a new movement, never teleport back to
    // the old full excursion or continue drifting toward the old center.
    for(int i=0;i<40;i++){
        auto old=v;
        v=sweep(fit,m,90,12+i*.15f,0,.15f,1);
        assert(fabsf(v.x-old.x)<.08f);
    }
    assert(fit.phase==Phase::Follow && v.x>mid+.16f);
    auto stopped=hold(fit,m,pose(90,18),18);
    assert(stopped.x>mid+.18f);
    centered(hold(fit,m,pose(90,18),240));
}
static void slowMotion(){
    for(int axis:{0,1}){
        RestFit fit;
        Motion m;
        hold(fit,m,pose(70));
        float prev=0;
        // 1.5 degrees/s for six seconds. The rest timer must not win
        // simply because each individual 10ms increment is small.
        for(int i=0;i<600;++i){
            float dp=axis?-.015f:0.f,dr=axis?0.f:.015f;
            auto v=sweep(fit,m,70+dp*i,dr*i,dp,dr,1);
            float travel=axis?v.y:v.x;
            assert(fit.phase!=Phase::Returning && travel>=prev-.001f);
            prev=travel;
        }
        assert(prev>(axis?.60f:.46f));
        centered(hold(fit,m,axis?pose(61):pose(70,9),260));
    }
}
static void tremor(){
    // 8 Hz, +/-0.12 degrees. Its gyro peaks near 6 deg/s despite negligible
    // displacement. Feed matching changes of gravity even during the return.
    for(int axis:{0,1}){
        RestFit fit;
        Motion m;
        hold(fit,m,pose(70));
        float p=70,r=0;
        auto shake=[&](int i,float tilt){
            float a=tilt+.12f*sinf(360*rad*8*i*dt);
            float nextP=axis?70-a:70, nextR=axis?0:a;
            auto v=sweep(fit,m,p,r,nextP-p,nextR-r,1);
            p=nextP;r=nextR;
            return v;
        };
        for(int i=1;i<=200;i++)centered(shake(i,0));
        sweep(fit,m,p,r,axis?-10:0,axis?0:10);
        if(axis)p-=10;else r+=10;
        int start=0,done=0;
        for(int i=1;i<=300;i++){
            auto v=shake(i,10);
            if(i==18)assert((axis?v.y:v.x)>.50f);
            if(!start && fit.phase==Phase::Returning)start=i;
            if(start)assert(fit.phase!=Phase::Follow);
            if(!done && fit.phase==Phase::Centered)done=i;
            if(done)centered(v);
        }
        printf("8 Hz %s tremor: returning %.2fs, centered %.2fs\n",
               axis?"pitch":"roll",start*dt,done*dt);
        assert(start>=18 && start<=22 && done>=163 && done<=167);
        assert(done-start>=144 && done-start<=146);
    }
}
static void pickup(){
    RestFit fit;
    Motion m;
    // Actual gravity readings in g. Interpolate between measured poses
    // with gyro rates matching the changing gravity vector.
    Sample flat={.297f,-.153f,.987f,-1.56f,4.12f,-.365f};
    Sample grip={.283f,.683f,.806f,-1.56f,4.12f,-.365f};
    Sample desk={.521f,-.039f,.916f,-1.56f,4.12f,-.365f};
    hold(fit,m,flat);
    assert(m.ready() && fit.mount.turn==4);
    Sample a=flat;
    for(auto b:{grip,desk,grip,desk,grip,desk}){
        Sample old=a;
        for(int i=1;i<=80;i++){
            float u=i/80.f;
            Sample s=b;
            s.ax=a.ax+(b.ax-a.ax)*u;
            s.ay=a.ay+(b.ay-a.ay)*u;
            s.az=a.az+(b.az-a.az)*u;
            float w=1.f/((s.ax*s.ax+s.ay*s.ay+s.az*s.az)*rad*dt);
            s.gx+=(s.ay*old.az-s.az*old.ay)*w;
            s.gy+=(s.az*old.ax-s.ax*old.az)*w;
            s.gz+=(s.ax*old.ay-s.ay*old.ax)*w;
            fit.feed(m,s,dt);old=s;
        }
        auto held=hold(fit,m,b,18);
        assert((b.ay>.5f?-held.y:held.y)>.94f);
        centered(hold(fit,m,b,245));
        assert(m.ready() && fit.mount.turn==4);
        assert(fabsf(fit.mean.gy-flat.gy)<1.e-4f);
        a=b;
    }
}
static void calibration(){
    for(Sample a : {Sample{1.1f,0,0,5,-7,3},Sample{0,-.91f,0,0,-5,-7},Sample{0,0,-1.05f,3,7,-1},Sample{0,0,1.01f,-2,5,-3},Sample{.66f,.68f,-.43f,6,-7,1},Sample{-.66f,.60f,-.50f,-1,-9,10}}){
        RestFit fit;
        Motion m;
        for(int i=0;i<100;i++){
            Sample noisy=a;
            noisy.ax+=i%2?.002f:-.002f;
            noisy.gy+=i%2?.1f:-.1f;
            fit.feed(m,noisy,dt);
        }
        assert(m.ready());
        auto y=fit.correct(a);
        assert(fabsf(y.ax)<.0001f && fabsf(y.ay-1)<.0001f && fabsf(y.az)<.0001f);
        assert(fabsf(y.gx)+fabsf(y.gy)+fabsf(y.gz)<.0001f);
        centered(fit.feed(m,a,dt));
        m.reset();fit.reset();
        for(int i=0;i<300;i++){
            Sample b=a;b.gx=i%2?4:-4;
            fit.feed(m,b,dt);
        }
        assert(!m.ready());
        for(int i=0;i<300;i++){
            Sample b=a;b.az+=(i%2?.05f:-.05f);
            fit.feed(m,b,dt);
        }
        assert(!m.ready());
    }
}
int main(){
    setvbuf(stdout,nullptr,_IONBF,0);
    calibration();
    for(float tilt:{0.f,28.f,44.9f,45.1f,63.f,90.f}){
        signs(tilt,0.f);signs(tilt,18.f);
    }
    pickup();
    timedReturn();
    fromDisplayed();
    interrupted();
    slowMotion();
    tremor();
    for(int sign : {-1,1}){
        for(int degrees:{5,10,14}){
            RestFit sensor;
            Motion motion;
            hold(sensor,motion,pose(70));
            sweep(sensor,motion,70,0,-sign*degrees,0);
            const auto at=hold(sensor,motion,pose(70-sign*degrees),18);
            const float expected=(sinf(degrees*rad)-.0061f)/(.241922f-.0061f);
            assert(fabsf(at.y*sign-expected)<.002f && fabsf(at.x)<.002f);
            printf("pitch input=%+d deg, output=%+.3f, summit=%+.0f px\n",
                sign*degrees,at.y,roundf(at.y*34));
        }
    }
    printf("PASS: 6 mounts, biased/noisy calibration, 12 pitch/roll grips, desk/hand cycles, slow travel, 8 Hz tremor, repeated return and interruption\n");
}
