#pragma once
#include "settings.h"

namespace prefs {
namespace gesture {
constexpr int extent=480,slop=12,threshold=extent*2/5;
inline bool horizontal(Page p){return p==Page::Demo || p==Page::Mountains;}
inline bool leading(Page p){return p==Page::Demo || p==Page::Settings;}
inline int axis(Page p,int x,int y){return horizontal(p)?x:y;}
inline int magnitude(int a){return a<0?-a:a;}
inline int directedDistance(Page p,int dx,int dy){
    const int along=axis(p,dx,dy);
    return leading(p)?along:-along;
}
// Lock exactly one axis. After capture even a long hold, a diagonal or
// a motion back through the starting point belongs to this page.
inline Page begin(Page current,int y0,int dx,int dy){
    const int ax=magnitude(dx),ay=magnitude(dy);
    if(current!=Page::None){
        const int back=-directedDistance(current,dx,dy);
        return back>=slop && back>=2*(horizontal(current)?ay:ax)?current:Page::None;
    }
    if(ay>=slop && ay>ax){
        if(y0<=92 && dy>0)return Page::Settings;
        if(y0>=388 && dy<0)return Page::Music;
    }
    if(ax>=slop && ax>=2*ay)return dx>0?Page::Demo:Page::Mountains;
    return Page::None;
}
inline int position(Page page,bool closing,int dx,int dy){
    const int n=(closing?extent:0)+directedDistance(page,dx,dy);
    return n<0?0:(n>extent?extent:n);
}
// Decide by final net travel, never by a peak reached along the way.
// E.g. a downward return starting on the volume bar has only 56 px left.
inline bool commit(Page page,bool closing,int shown,int x0,int y0){
    const int distance=closing?extent-shown:shown;
    const int start=axis(page,x0,y0);
    const int room=leading(page)!=closing ? extent-1-start : start;
    return distance>=threshold || (room<threshold && distance>=48 && room-distance<=10);
}
}
}
