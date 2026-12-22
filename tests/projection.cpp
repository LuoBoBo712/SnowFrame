// Host-only test driver. The sole renderer dependency is board/components/snow/frame.cpp.
// Run via projection.py. The output directory is the process working directory.
#include "frame.h"
#include "../board/main/meili_meta.h"
#include "../board/main/close_meta.h"
#include "../board/main/sensors.h"
#include "../board/main/follow.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {
using snow::Pixel;
constexpr int W=snow::Width, H=snow::Height, strip=20, guard=64, edge=5;
static_assert(W==480 && H==480 && W%strip==0 && sizeof(Pixel)==2);
constexpr int count=W*H, area=strip*H;
Pixel tile[area+guard*2], front[count], frame[count];
unsigned char rgb[3*count];
int second=snow::demoSecond, day=snow::defaultDay;
bool fog=true,restDemo=false;
static bool loadClose(){
    alignas(16) static unsigned char file[closeSize];
    auto name=std::getenv("CLOSE_PACK");
    FILE* f=std::fopen(name?name:"board/main/GGCLOSE.BIN","rb");
    if(!f)return false;
    bool ok=std::fread(file,1,sizeof file,f)==sizeof file && std::fgetc(f)==EOF;
    std::fclose(f);
    return ok&&snow::selectClose(file);
}
static bool loadEast(){
    alignas(16) static unsigned char file[meiliSize];
    auto name=std::getenv("MEILI_PACK");
    FILE* f=std::fopen(name?name:"board/main/MEILI30.BIN","rb");
    if(!f)return false;
    bool ok=std::fread(file,1,sizeof file,f)==sizeof file && std::fgetc(f)==EOF;
    std::fclose(f);
    return ok&&snow::selectMeili(file);
}

[[noreturn]] void fail(const char *why,snow::View pose={},int x=-1,int y=-1) {
    std::fprintf(stderr,"%s at pose (%+.4f,%+.4f) pixel (%d,%d)\n",why,pose.x,pose.y,x,y);
    std::exit(1);
}

// Use the exact row stride and strip count of the display driver. Complementary
// fills make skipped pixels detectable even when 0x0000 or 0xffff are valid.
void draw(Pixel *dst,snow::View pose,float wind,bool repeat) {
    snow::prepareLight(day,second);snow::prepareView(pose,wind);
    for(int pass=0;pass<=(repeat?1:0);++pass){
        const Pixel mark=pass?0x5aa5:0xa55a;
        for(int x=0;x<W;x+=strip){
            std::fill_n(tile,area+guard*2,mark);
            if(!snow::renderColumns(tile+guard,x,strip,pose,wind,fog,second,day,nullptr))
                fail("renderColumns rejected valid strip",pose,x,0);
            for(int i=0;i<guard;++i){
                if(tile[i]!=mark || tile[guard+area+i]!=mark)
                    fail("strip guard overwritten",pose,x,i);
            }
            for(int i=0;i<area;++i){
                int col=x+i%strip, row=i/strip, k=row*W+col;
                Pixel p=tile[guard+i];
                if(pass && p!=dst[k])fail("unwritten or non-repeatable pixel",pose,col,row);
                if(dst!=front && (col<edge || col>=W-edge || row<edge || row>=H-edge) && p!=front[k])
                    fail("fixed rim changed",pose,col,row);
                dst[k]=p;
            }
        }
    }
}

// Bit replication is lossless for the original RGB565 values. The PNGs and
// PPMs can be reduced back to the same 5/6/5 bits without rounding.
void expand(){
    for(int i=0;i<count;++i){
        const unsigned p=frame[i],r=p>>11,g=(p>>5)&63,b=p&31;
        rgb[3*i]=(r<<3)|(r>>2);
        rgb[3*i+1]=(g<<2)|(g>>4);
        rgb[3*i+2]=(b<<3)|(b>>2);
    }
}
void save(int index){
    char name[64];
    std::snprintf(name,sizeof name,"pose-%02d.ppm",index);
    FILE* f=std::fopen(name,"wb");
    if(!f)fail("cannot open PPM");
    expand();
    if(std::fprintf(f,"P6\n%d %d\n255\n",W,H)<0 ||
        std::fwrite(rgb,1,sizeof rgb,f)!=sizeof rgb || std::fclose(f)!=0)fail("cannot write PPM");
}

void check(){
    draw(front,{0,0},0,true);
    if(std::all_of(front,front+count,[](Pixel x){return x==front[0];}))fail("blank front");
    int maxChanged=0,index=0;
    std::printf("{\n  \"width\":%d,\"height\":%d,\"columns\":%d,\"cache\":false,"
        "\"day\":%d,\"second\":%d,\"clouds\":%s,\n"
        "  \"poses\":81,\"passes_per_pose\":2,\"rim_width\":%d,\"rim_pixels_per_pose\":%d,\n"
        "  \"samples\":[\n",W,H,strip,day,second,fog?"true":"false",edge,
        count-(W-2*edge)*(H-2*edge));
    // The nine full-size outputs are in raster order, from (-1,-1) to (+1,+1).
    for(int j=-4;j<=4;++j)for(int i=-4;i<=4;++i){
        snow::View v={i*.25f,j*.25f};
        draw(frame,v,0,true);
        int changed=0;
        for(int k=0;k<count;++k)changed+=frame[k]!=front[k];
        if(i==0&&j==0&&changed)fail("center is not reproducible",v);
        if((std::abs(i)==4 || std::abs(j)==4) && !changed)fail("no movement at full tilt",v);
        maxChanged=std::max(maxChanged,changed);
        if(i%4==0&&j%4==0)save(index++);
        std::printf("    {\"x\":%.2f,\"y\":%.2f,\"changed_pixels\":%d}%s\n",v.x,v.y,changed,
            i==4&&j==4?"":",");
    }
    std::printf("  ],\n  \"max_changed_pixels\":%d,\"rim_errors\":0,\"guard_errors\":0,"
        "\"repeat_errors\":0\n}\n",maxChanged);
}

void movie(int total){
#ifdef _WIN32
    if(_setmode(_fileno(stdout),_O_BINARY)==-1)fail("cannot set stdout binary mode");
#endif
    draw(front,{0,0},0,false);
    constexpr snow::View route[]={{0,0},{0,-1},{0,1},{0,0},{-1,0},{1,0},{0,0},{-1,1},{1,-1},{0,0}};
    snow::View shown{},target{};
    snow::Motion sensor;
    board::RestFit fit;
    int tick=0;
    for(int i=0;i<total;++i){
        double t=double(i)/(total-1),u=9*t;
        int k=std::min(8,int(u));
        float a=float(u-k);a=a*a*(3-2*a);
        snow::View v={route[k].x+(route[k+1].x-route[k].x)*a,
                      route[k].y+(route[k+1].y-route[k].y)*a};
        // Keep lighting fixed. Match the cloud period of the board's renderer.
        if(restDemo){
            // Repeat the two board checks. For the final gesture, interrupt a
            // rightward return by moving left without resetting the sensor.
            while(tick*30<=i*100){
                auto part=[&](int start){return std::clamp((tick-start)*.2f,0.f,10.f);};
                auto rate=[&](int start){return tick>start&&tick<=start+50?20.f:0.f;};
                float p=(part(110)+part(445))*.01745329252f;
                float r=(part(770)-1.6f*part(920))*.01745329252f;
                float dr=rate(770)-1.6f*rate(920);
                target=fit.feed(sensor,{sinf(r),cosf(p)*cosf(r),sinf(p)*cosf(r),
                    -rate(110)-rate(445),-dr*sinf(p),dr*cosf(p)},.01f,&shown);
                ++tick;
            }
            v=target;
            if((i==124||i==224||i==358)&&(v.x||v.y))fail("did not return",v);
        }
        shown=board::advance(shown,v,restDemo&&fit.phase==board::RestFit::Phase::Returning);
        draw(frame,shown,float(std::sin(12*t*6.283185307179586/64)),false);
        expand();
        if(std::fwrite(rgb,1,sizeof rgb,stdout)!=sizeof rgb)fail("video pipe write failed");
    }
}
}
int main(int argc,char** argv){
    int frames=0;
    bool meili=false;
    for(int i=1;i<argc;++i){
        if(!std::strcmp(argv[i],"--meili"))meili=true;
        else if(!std::strcmp(argv[i],"--return"))restDemo=true;
        else if(!std::strcmp(argv[i],"--no-clouds"))fog=false;
        else if(!std::strcmp(argv[i],"--second")&&i+1<argc)second=std::atoi(argv[++i]);
        else if(!std::strcmp(argv[i],"--day")&&i+1<argc)day=std::atoi(argv[++i]);
        else if(!std::strcmp(argv[i],"--frames")&&i+1<argc)frames=std::atoi(argv[++i]);
        else fail("unsupported argument");
    }
    if(second<0||second>=86400||frames<0||frames==1)fail("invalid time or frame count");
    if(meili?!loadEast():!loadClose())fail("scene pack");
    if(frames)movie(frames);else check();
    return 0;
}
