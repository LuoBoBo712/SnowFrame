#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "menu_slide.h"

namespace {
using snow::Pixel;
using prefs::Page;
constexpr int width=snow::Width, height=snow::Height, strip=20;
static_assert(width==480 && height==480 && width%strip==0);
constexpr int pixels=width*height;
constexpr int margin=width+32;
constexpr Page pages[]={Page::Settings,Page::Music,Page::Demo,Page::Mountains};

template<int N> struct Guarded {
    Pixel storage[N+2*margin];
    Pixel* data(){return storage+margin;}
    void fill(){
        std::fill(storage,storage+margin,Pixel(0x501d));
        std::fill(data()+N,data()+N+margin,Pixel(0xf3c2));
    }
    void check(){
        for(int i=0;i<margin;i++){
            assert(storage[i]==0x501d);
            assert(data()[N+i]==0xf3c2);
        }
    }
};

Guarded<pixels> menu,full,packed;
Guarded<strip*height> tile;
Pixel original[pixels],background[pixels];
unsigned frameCount=0;

void init(){
    menu.fill();packed.fill();
    for(int y=0;y<height;y++)for(int x=0;x<width;x++){
        // Distinguish adjacent rows, columns and the two source images.
        const int offset=y*width+x;
        menu.data()[offset]=original[offset]=Pixel((x*211+y*313+x*y*23)&0x7fff);
        packed.data()[(x/strip)*strip*height+y*strip+x%strip]=original[offset];
        background[offset]=Pixel(0x8000|((x*107+y*233+x*y*17)&0x7fff));
    }
}

// Verify the part of the original menu actually visible after translation.
// A darkened shadow is allowed in a narrow strip on the background only.
void verifyPixels(const slide::State& state){
    const int shown=state.shown;
    assert(shown>=0 && shown<=width);
    if(!shown){
        assert(!std::memcmp(full.data(),background,sizeof background));
        return;
    }
    if(shown==width){
        assert(!std::memcmp(full.data(),original,sizeof original));
        return;
    }
    int dx=0,dy=0;
    const int hidden=width-shown;
    switch(state.page){
        case Page::Settings:  dy=-hidden;break;
        case Page::Music:     dy= hidden;break;
        case Page::Demo:      dx=-hidden;break;
        case Page::Mountains: dx= hidden;break;
        default:assert(false);
    }
    const int left=std::max(dx,0),top=std::max(dy,0);
    const int right=width+std::min(dx,0),bottom=height+std::min(dy,0);
    for(int y=0;y<height;y++)for(int x=0;x<width;x++){
        const Pixel got=full.data()[y*width+x];
        if(x>=left && x<right && y>=top && y<bottom){
            assert(got==original[(y-dy)*width+x-dx]);
        }else{
            const Pixel old=background[y*width+x];
            int distance=std::max({left-x,x-right+1,top-y,y-bottom+1});
            // Compare the packed implementation against a scalar reference
            // per channel. No red/blue bleed or resampling is allowed.
            const int gain=distance>12?32:19+distance;
            const int red=((old>>11)&31)*gain/32;
            const int green=((old>>5)&63)*gain/32;
            const int blue=(old&31)*gain/32;
            assert(got==Pixel((red<<11)|(green<<5)|blue));
        }
    }
}

void verifyFrame(const slide::State& state){
    ++frameCount;
    full.fill();
    std::memcpy(full.data(),background,sizeof background);
    slide::blend(full.data(),0,width,menu.data(),state);
    full.check();
    verifyPixels(state);
    // Alternate left-to-right with independent even and odd producers.
    for(int i=0;i<width/strip;i++){
        constexpr int half=width/(2*strip);
        const int x=strip*((frameCount&1)?i:(2*(i%half)+i/half));
        bool covered=state.shown==width || (state.page==Page::Demo && state.shown>=x+strip) ||
            (state.page==Page::Mountains && state.shown>=width-x);
        assert(covered==state.covers(x,strip));
        tile.fill();
        // Fully covered strips can omit the background pass entirely.
        if(covered)std::fill_n(tile.data(),strip*height,Pixel(0xfbf7));
        else for(int y=0;y<height;y++)
            std::memcpy(tile.data()+y*strip,background+y*width+x,strip*sizeof(Pixel));
        slide::blend(tile.data(),x,strip,state.horizontal()?menu.data():packed.data(),state,true);
        packed.check();
        tile.check();
        for(int y=0;y<height;y++)
            assert(!std::memcmp(tile.data()+y*strip,full.data()+y*width+x,strip*sizeof(Pixel)));
    }
    menu.check();
    assert(!std::memcmp(original,menu.data(),sizeof original));
}

void settled(const slide::State& state,Page page){
    assert(!state.active());
    assert(state.page==page);
    assert(state.shown==(page==Page::None?0:width));
}

int64_t travel(Page page,bool entering,int64_t start,bool draw){
    slide::Motion motion;
    const auto from=entering?Page::None:page;
    const auto to=entering?page:Page::None;
    motion.reset(from);
    settled(motion.update(from,start),from);
    auto state=motion.update(to,start);
    assert(state.active() && state.page==page);
    assert(state.shown==(entering?0:width));
    if(draw)verifyFrame(state);
    int64_t dt=0;
    int changes=0;
    while(state.active()){
        dt+=1000;
        assert(dt<=400000);
        const auto before=state.shown;
        state=motion.update(to,start+dt);
        assert(int(state.shown)<=width && int(state.shown)>=0);
        assert(entering?state.shown>=before:state.shown<=before);
        if(state.active())assert(state.page==page);
        if(before!=state.shown)++changes;
        if(draw && (dt%17000==0 || !state.active()))verifyFrame(state);
    }
    settled(state,to);
    assert(dt>=200000 && dt<=320000);
    assert(changes>100);
    settled(motion.update(to,start+dt+60000000),to);
    return dt;
}

void switchAtLateFrame(Page page){
    // With no frame between input changes, advance to the touch time
    // before reversing. A stall must not advance the wrong direction.
    slide::Motion motion,reference;
    constexpr int64_t t=123000456789LL;
    motion.update(page,t);
    reference.update(page,t);
    const auto reversed=motion.update(Page::None,t+117000);
    const auto continued=reference.update(page,t+117000);
    assert(reversed.active() && reversed.shown==continued.shown);
    settled(motion.update(Page::None,t+234000),Page::None);
    motion.reset(page);
    motion.update(Page::None,t+300000);
    const auto reopened=motion.update(page,t+417000);
    assert(reopened.active() && reopened.shown==width-continued.shown);
    settled(motion.update(page,t+534000),page);
    // The transition may be cancelled before any pixels appear.
    motion.reset();
    assert(motion.update(page,t+600000).active());
    settled(motion.update(Page::None,t+600000),Page::None);
}

void followAndRelease(Page page){
    for(bool closing:{false,true}){
        const auto from=closing?page:Page::None;
        for(int shown=0;shown<=width;shown++){
            slide::Motion motion;
            motion.reset(from);
            int64_t now=(1LL<<32)-12000;
            for(int offset:{31,273,120,shown}){
                const auto a=motion.update(from,now,{page,offset});
                assert(a.active() && a.page==page && a.shown==offset);
                now+=5000000;
                const auto b=motion.update(from,now,{page,offset});
                assert(b.active() && b.page==page && b.shown==offset);
                now+=27000;
            }
            const bool move=(closing?width-shown:shown)>=192;
            const Page destination=closing!=move?page:Page::None;
            int last=shown;
            for(int k=0;k<14;++k){
                const auto a=motion.update(destination,now);
                assert(a.shown>=0 && a.shown<=width);
                assert(destination==Page::None?a.shown<=last:a.shown>=last);
                if(a.active())assert(a.page==page);
                last=a.shown;
                now+=26000;
            }
            settled(motion.update(destination,now),destination);
        }
    }
}
void invalid(){
    full.fill();
    std::memcpy(full.data(),background,sizeof background);
    slide::State s{Page::Demo,240,true};
    slide::blend(nullptr,0,strip,menu.data(),s);
    slide::blend(full.data(),0,strip,nullptr,s);
    slide::blend(full.data(),-1,strip,menu.data(),s);
    slide::blend(full.data(),0,0,menu.data(),s);
    slide::blend(full.data(),0,-1,menu.data(),s);
    slide::blend(full.data(),1,width,menu.data(),s);
    slide::blend(full.data(),0,width+1,menu.data(),s);
    slide::blend(full.data(),width,strip,menu.data(),s);
    slide::blend(full.data(),width-strip+1,strip,menu.data(),s);
    for(Page page:pages){
        slide::blend(full.data(),0,width,menu.data(),{page,width+1,true});
        slide::blend(full.data(),0,width,menu.data(),{page,-1,true});
    }
    slide::blend(full.data(),0,width,menu.data(),{Page::None,width,true});
    full.check();
    menu.check();
    assert(!std::memcmp(full.data(),background,sizeof background));
    assert(!std::memcmp(menu.data(),original,sizeof original));
}

void reverse(Page page,bool entering,int64_t base){
    slide::Motion motion;
    const auto from=entering?Page::None:page;
    const auto to=entering?page:Page::None;
    motion.reset(from);
    motion.update(to,base);
    int64_t time=base+83000;
    auto state=motion.update(to,time);
    assert(state.active() && state.shown>0 && state.shown<width);
    verifyFrame(state);
    for(int i=0;i<8;i++){
        const bool back=(i%2==0);
        const auto target=back?from:to;
        auto flip=motion.update(target,time);
        assert(flip.active() && flip.page==page && state.shown==flip.shown);
        auto still=motion.update(target,time);
        assert(still.active() && still.shown==flip.shown);
        time+=12000;
        state=motion.update(target,time);
        assert(state.active() && state.page==page);
        assert(target==Page::None?state.shown<=flip.shown:state.shown>=flip.shown);
    }
    verifyFrame(state);
    settled(motion.update(to,time+60000000),to);
    motion.update(from,time+70000000);
    motion.reset(page);
    settled(motion.update(page,time+70010000),page);
    motion.reset();
    settled(motion.update(Page::None,time+70020000),Page::None);
}
}

int main(){
    init();
    invalid();
    for(Page page:pages){
        for(int shown=0;shown<=width;++shown)
            verifyFrame({page,shown,true});
        followAndRelease(page);
        switchAtLateFrame(page);
        const auto open=travel(page,true,0,true);
        const auto close=travel(page,false,0,true);
        constexpr int64_t base[]={ (int64_t(1)<<31)-120000,
                                   (int64_t(1)<<32)-120000,
                                   (int64_t(1)<<47)-120000 };
        for(auto t:base){
            assert(travel(page,true,t,false)==open);
            assert(travel(page,false,t,false)==close);
            reverse(page,true,t);
            reverse(page,false,t);
        }
        std::printf("PASS page %d: enter %d ms, exit %d ms, continuous reversals\n",
                    int(page),int(open/1000),int(close/1000));
    }
    std::puts("PASS drag hold, reverse and release from 481 offsets in both directions per page");
    std::puts("PASS packed vertical strips and row-major horizontal strips, 481 offsets in each direction, covered-strip optimization and invalid inputs");
    std::puts("PASS first and last frames, frozen timestamp, long pause, reset and 64-bit time");
    std::printf("PASS %u frames: exact menu, bounded shadow, 480x480 vs 24 strips, guards and immutable cache\n",frameCount);
}
