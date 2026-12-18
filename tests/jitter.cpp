// Host-only replay. Build against the desired revision's board/main and
// board/components/snow include paths, linking its frame.cpp.
#include "sensors.h"
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <initializer_list>

using Phase = board::RestFit::Phase;
static int failures;
static void check(bool ok, const char *why) {
    if (!ok) { ++failures; std::printf("  FAIL %s\n", why); }
}

struct Rig {
    board::RestFit fit{};
    snow::Motion motion{};
    snow::View view{};
    int hz;
    float dt, strength, pitch=0, roll=0;
    uint32_t seed=0x92834u;
    float noise(float amplitude) {
        seed=1664525u*seed+1013904223u;
        return strength*amplitude*(float(seed>>8)/8388608.f-1.f);
    }
    void sample(float p, float r) {
        // Upright +Y. Gravity in body coordinates follows da/dt = -omega x a.
        // Use interval-average angular rates in deg/s with a fixed DC bias.
        constexpr float rad=.01745329252f;
        const float mid=.5f*(p+pitch)*rad, dr=(r-roll)*hz;
        snow::Sample s{
            sinf(r*rad)+noise(.0015f),
            cosf(p*rad)*cosf(r*rad)+noise(.0015f),
            sinf(p*rad)*cosf(r*rad)+noise(.0015f),
            -1.56f-(p-pitch)*hz+noise(.18f),
            4.12f-dr*sinf(mid)+noise(.18f),
            -.365f+dr*cosf(mid)+noise(.18f)
        };
        pitch=p; roll=r;
        view=fit.feed(motion,s,dt);
        check(std::isfinite(view.x)&&std::isfinite(view.y),"invalid output");
    }
    Rig(int rate, bool noisy):hz(rate),dt(1.f/rate),strength(noisy?1.f:0.f) {
        for(int i=0;i<3*hz;++i) sample(0,0);
        check(motion.ready() && fit.phase==Phase::Centered,"initial calibration");
    }
    void sweep(float p, float r, int steps) {
        const float p0=pitch,r0=roll;
        bool premature=false;
        for(int i=1;i<=steps;++i) {
            sample(p0+(p-p0)*i/steps,r0+(r-r0)*i/steps);
            premature |= fit.phase==Phase::Returning;
        }
        check(!premature && fit.phase==Phase::Follow,"return during turn");
    }
};

static void hold(int hz, bool vertical, float freq, float amp) {
    Rig rig(hz,amp>0);
    const float p=vertical?10:0, r=vertical?0:10;
    rig.sweep(p,r,2*hz/5);
    check((vertical?rig.view.y:rig.view.x)>.40f,"no visible tilt");
    int start=-1,center=-1;
    bool interrupted=false;
    float residual=0, prev=2;
    bool backwards=false;
    for(int i=1;i<=5*hz;++i) {
        const float a=6.283185307f*i/hz;
        // Primary tremor plus a smaller perpendicular component.
        const float main=amp*sinf(a*freq), side=.5f*amp*sinf(a*7.7f);
        rig.sample(p+(vertical?main:side),r+(vertical?side:main));
        const auto phase=rig.fit.phase;
        const float span=hypotf(rig.view.x,rig.view.y);
        if(start<0 && phase==Phase::Returning) start=i;
        if(start>=0 && phase==Phase::Follow) interrupted=true;
        if(center<0 && phase==Phase::Centered) center=i;
        if(center>=0 && phase!=Phase::Centered) interrupted=true;
        if(start>=0 && span>prev+.001f) backwards=true;
        if(center>=0 || i>=3*hz) residual=fmaxf(residual,span);
        prev=span;
    }
    const float delay=start*rig.dt, duration=(center-start)*rig.dt;
    std::printf("%3d Hz %s %.2f deg @ %4.1f Hz  return %.3f s  duration %.3f s  residual %.5f\n",
                hz,vertical?"pitch":"roll ",amp,freq,start<0?-1.f:delay,center<0?-1.f:duration,residual);
    // During tremor the endpoint is ambiguous by a fraction of a cycle.
    const float tolerance=amp ? .04f : rig.dt;
    check(start>0 && fabsf(delay-.20f)<=tolerance+.001f,"rest delay");
    check(center>start && fabsf(duration-1.45f)<=rig.dt+.001f,"return duration");
    check(!interrupted && !backwards,"tremor interrupted return");
    check(residual<.005f,"center instability");
}

static void reverse(int hz) {
    Rig rig(hz,true);
    rig.sweep(10,0,2*hz/5);
    for(int i=0;i<4*hz/5;++i) rig.sample(10,0);
    check(rig.fit.phase==Phase::Returning && rig.view.y>.15f,"mid-return setup");
    int wake=-1;
    for(int i=1;i<=hz/2;++i) {
        rig.sample(10-28.f*i/hz,0);
        if(wake<0 && rig.fit.phase==Phase::Follow) wake=i;
    }
    std::printf("%3d Hz reverse wake %.3f s  y %+.3f\n",hz,wake*rig.dt,rig.view.y);
    check(wake>0 && wake<=hz/10 && rig.view.y<-.2f,"deliberate reversal ignored");
    for(int i=0;i<3*hz;++i) rig.sample(-4,0);
    check(rig.fit.phase==Phase::Centered && fabsf(rig.view.y)<.005f,"second return");
}

static void saturated(int hz) {
    Rig rig(hz,true);
    rig.sweep(22,0,hz);
    check(rig.view.y>.98f,"failed to saturate");
    // Keep rotating by 5 deg/s for 2 s after the displayed pose clips.
    rig.sweep(32,0,2*hz);
    check(rig.view.y>.98f,"clipped turn lost");
    for(int i=0;i<3*hz;++i) rig.sample(32,0);
    check(rig.fit.phase==Phase::Centered && fabsf(rig.view.y)<.005f,"return after clipping");
}

int main() {
    for(int hz:{50,100}) {
        for(bool vertical:{false,true}) {
            hold(hz,vertical,0,0);
            hold(hz,vertical,6,.12f);
            hold(hz,vertical,6,.22f);
            hold(hz,vertical,8.5f,.18f);
            hold(hz,vertical,11,.22f);
        }
        reverse(hz);
        saturated(hz);
    }
    std::printf("Jitter replay failures %d\n",failures);
    return failures?1:0;
}
