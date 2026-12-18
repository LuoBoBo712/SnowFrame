#include "../board/main/rotation.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace R = board::rotation;
using P = R::Pixel;
constexpr int W=480, C=20, K=W*C, G=32;
static_assert(R::width==W && R::columns==C && sizeof(P)==2);
alignas(16) static P input[K+2*G], output[K+2*G];
static P logical[W*W], panel[W*W];
static unsigned char hits[W*W];

static void check(bool ok, const char* what, int q, int x, int y) {
    if(ok) return;
    std::fprintf(stderr,"rotation %d deg: %s at (%d,%d)\n",90*q,what,x,y);
    std::exit(1);
}

struct Point { int x,y; };
static Point clockwise(int x,int y,int q) {
    while(q--) {
        int old=x;
        x=W-1-y;
        y=old;
    }
    return {x,y};
}

// Together the two pattern passes uniquely identify every source coordinate.
// The third pass is a red summit, white ridge and four distinct corner markers.
static P pixel(int x,int y,int pass) {
    unsigned k=y*W+x;
    if(pass==0) return P(40503u*k+0x3ca9u);
    if(pass==1) return P((k>>16)*0x573bu+0x1248u);
    if(y<8 || y>=W-8) {
        if(x<8) return y<8 ? 0x07e0 : 0x001f;
        if(x>=W-8) return y<8 ? 0xffe0 : 0xf81f;
    }
    if(x==W/2 && y==0) return 0xf800;
    return std::abs(x-W/2)*2<=y ? 0xffff : 0x19ae;
}

static void test(int q,int pass) {
    std::fill_n(hits,W*W,0);
    for(int y=0;y<W;++y) for(int x=0;x<W;++x)
        logical[y*W+x]=pixel(x,y,pass);

    for(int start=W-C;start>=0;start-=C) {
        auto win=R::window(start,q);
        auto a=clockwise(start,0,q), b=clockwise(start+C-1,W-1,q);
        check(win.x==std::min(a.x,b.x) && win.y==std::min(a.y,b.y) &&
              win.w==std::abs(a.x-b.x)+1 && win.h==std::abs(a.y-b.y)+1,
              "wrong window",q,start,pass);
        std::fill_n(input,K+2*G,0x5aa5);
        std::fill_n(output,K+2*G,0xb17c);
        P* src=input+G;
        P* dst=(q&1) ? output+G : src;
        for(int y=0;y<W;++y)
            std::copy_n(logical+y*W+start,C,src+y*C);
        R::pack(dst,src,q);
        for(int i=0;i<G;++i)
            check(input[i]==0x5aa5 && input[G+K+i]==0x5aa5 &&
                  output[i]==0xb17c && output[G+K+i]==0xb17c,
                  "strip guard overwritten",q,start,i);
        if(dst!=src) for(int i=0;i<K;++i)
            check(src[i]==logical[(i/C)*W+start+i%C],"source overwritten",q,start,i);
        for(int j=0;j<win.h;++j) for(int i=0;i<win.w;++i) {
            int x=win.x+i,y=win.y+j,t=y*W+x;
            check(!hits[t]++,"overlap",q,x,y);
            P wire=dst[j*win.w+i];
            panel[t]=P((wire>>8)|(wire<<8));
        }
    }
    for(int y=0;y<W;++y) for(int x=0;x<W;++x) {
        auto p=clockwise(x,y,q);
        int t=p.y*W+p.x;
        check(hits[t]==1,"missing pixel",q,p.x,p.y);
        check(panel[t]==logical[y*W+x],"RGB565 mismatch",q,x,y);
        if(pass==0) {
            R::touch(p.x,p.y,q);
            check(p.x==x && p.y==y,"touch inverse",q,x,y);
        }
    }
    if(pass==2) {
        constexpr Point top[]={{240,0},{479,240},{239,479},{0,239}};
        auto p=top[q];
        check(panel[p.y*W+p.x]==0xf800,"summit direction",q,p.x,p.y);
    }
}

int main() {
    R::Gravity gravity;
    constexpr int ax[]={0,1,0,-1}, ay[]={1,0,-1,0};
    for(int i=1;i<=4;++i) {
        int q=i%4,changes=0;
        for(int n=0;n<100;++n)
            changes+=gravity.update(ax[q],ay[q],0,.01f,true);
        check(changes==1 && gravity.q==q,"gravity direction",q,gravity.q,changes);
        for(int pass=0;pass<3;++pass) test(q,pass);
    }
    std::puts("rotation OK: 4 orientations, 24 strips/frame, 3 patterns, 921600 touch points");
}
