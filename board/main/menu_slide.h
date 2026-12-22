#pragma once
#include "menu_drag.h"
#include <stdint.h>
#include <cstring>

// Menu coordinates always precede the final panel rotation. The same
// displacement therefore applies to all four gravity orientations.
namespace slide {
using prefs::Page;
using snow::Pixel;
constexpr int extent=prefs::gesture::extent;
constexpr int64_t durationUs=260000;
struct State {
    Page page=Page::None;
    int shown=0;
    bool moving=false;
    bool active()const{return moving;}
    bool horizontal()const{return prefs::gesture::horizontal(page);}
    bool leading()const{return prefs::gesture::leading(page);}
    // Skip mountain rendering only if the menu covers an entire strip.
    bool covers(int x,int width)const{
        if(page==Page::None)return false;
        if(shown>=extent)return true;
        if(!horizontal())return false;
        return leading()?x+width<=shown:x>=extent-shown;
    }
};
class Motion {
    Page page_=Page::None;
    int64_t phase_=0,stamp_=0;
    bool opening_=false;
    bool following_=false,settling_=false;
    int origin_=0,position_=0;
    int64_t began_=0,travel_=0;
public:
    void reset(Page target=Page::None){
        page_=target;
        opening_=target!=Page::None;
        phase_=opening_?durationUs:0;
        stamp_=0;
        following_=settling_=false;
    }
    State update(Page target,int64_t nowUs,prefs::Drag drag={}){
        if(drag.page!=Page::None){
            // Signed screen travel is already in logical pixels. Holding
            // still cannot advance time, and reversing adds no easing lag.
            page_=drag.page;
            position_=drag.shown<0?0:(drag.shown>extent?extent:drag.shown);
            following_=true;
            settling_=false;
            stamp_=nowUs;
            return {page_,position_,true};
        }
        if(following_ || settling_){
            if(target!=Page::None && target!=page_){
                reset();
            }else{
                const bool open=target!=Page::None;
                const int destination=open?extent:0;
                if(following_ || opening_!=open){
                    following_=false;settling_=true;
                    opening_=open;
                    origin_=position_;
                    const int length=open?extent-origin_:origin_;
                    // Ease out from the last displayed pixel. Short pulls
                    // return faster. Never replay a full-width transition.
                    travel_=90000+length*350;
                    const auto gap=nowUs-stamp_;
                    began_=nowUs-(gap>24000?24000:(gap>0?gap:0));
                }
                stamp_=nowUs;
                if(nowUs-began_<travel_ && position_!=destination){
                    const float left=float(travel_-(nowUs-began_))/travel_;
                    position_=int(destination+(origin_-destination)*left*left+.5f);
                    if(position_!=destination)return {page_,position_,true};
                }
                reset(target);
                return {target,destination,false};
            }
        }
        const int64_t dt=nowUs>stamp_?nowUs-stamp_:0;
        stamp_=nowUs;
        // Advance the old trajectory before changing direction. Reversals
        // keep the current position, even when the display missed frames.
        if(page_!=Page::None){
            if(opening_)phase_=dt>=durationUs-phase_?durationUs:phase_+dt;
            else phase_=dt>=phase_?0:phase_-dt;
        }
        if(target!=Page::None && target!=page_){
            page_=target;
            phase_=0;
        }
        opening_=target!=Page::None;
        if(!opening_ && phase_==0){page_=Page::None;return {};}
        const float t=float(phase_)/durationUs;
        int px=int(extent*(t*t*(3.f-2.f*t))+.5f);
        return {page_,px,opening_?phase_<durationUs:true};
    }
};
// Feather only the moving boundary on the exposed mountain. Never fade
// the text or resample the menu, and leave both endpoints pixel-exact.
inline Pixel shade(Pixel p,unsigned d){
    const unsigned gain=32-(12-d);
    return Pixel((((p&0xf81fu)*gain>>5)&0xf81fu)|(((p&0x07e0u)*gain>>5)&0x07e0u));
}
inline void blend(Pixel* tile,int x,int width,const Pixel* cache,State s,bool packedVertical=false){
    if(!tile || !cache || width<=0 || x<0 || width>extent-x ||
       s.page==Page::None || s.shown<=0 || s.shown>extent)return;
    const bool lead=s.leading();
    const int delta=lead?s.shown-extent:extent-s.shown;
    const int lo=lead?0:delta,hi=lead?s.shown:extent;
    if(s.horizontal()){
        const int a=x>lo?x:lo,b=x+width<hi?x+width:hi;
        const int shadowLo=lead?hi:lo-12,shadowHi=lead?hi+12:lo;
        const int u=x>shadowLo?x:shadowLo,v=x+width<shadowHi?x+width:shadowHi;
        if(a>=b && u>=v)return;
        for(int y=0;y<extent;++y){
            Pixel* dst=tile+y*width;
            if(a<b)std::memcpy(dst+(a-x),cache+y*extent+(a-delta),(b-a)*sizeof(Pixel));
            for(int k=u;k<v;++k)dst[k-x]=shade(dst[k-x],lead?k-hi:lo-1-k);
        }
    }else{
        // Vertical motion preserves strip boundaries. The two render
        // workers cache their own 20 x 480 regions in display order, so
        // all visible rows are contiguous: one read per strip, not 480.
        if(packedVertical){
            if(width!=20 || x%20)return;
            std::memcpy(tile+lo*width,cache+x*extent+(lo-delta)*width,
                        (hi-lo)*width*sizeof(Pixel));
        }else for(int y=lo;y<hi;++y)
            std::memcpy(tile+y*width,cache+(y-delta)*extent+x,width*sizeof(Pixel));
        for(int d=0;d<12;++d){
            int y=lead?hi+d:lo-1-d;
            if(y<0 || y>=extent)break;
            Pixel* dst=tile+y*width;
            for(int i=0;i<width;++i)dst[i]=shade(dst[i],d);
        }
    }
}
}
