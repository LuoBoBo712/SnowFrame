#pragma once
#include <stdint.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

namespace board::rotation {
// q counts clockwise quarter turns of the image relative to the native
// 0xA0 panel configuration. Both input and output are 480 px squares.
using Pixel=uint16_t;
constexpr int width=480,columns=20,size=width*columns;
struct Window {int x,y,w,h;};
constexpr Window window(int x,int q){
    int start=(q&2)?width-columns-x:x;
    return (q&1)?Window{0,start,width,columns}:Window{start,0,columns,width};
}
inline void touch(int& x,int& y,int q){
    const int a=x,b=y;
    switch(q){
        case 1:x=b;y=width-1-a;break;
        case 2:x=width-1-a;y=width-1-b;break;
        case 3:x=width-1-b;y=a;break;
    }
}
#if defined(__XTENSA__) && defined(CONFIG_IDF_TARGET_ESP32S3)
// Both 128-bit loads precede either store. Unzip the even and odd bytes,
// then interleave them in reverse order without reversing the pixels.
// PIE rounds addresses down to 16 bytes, so only use aligned buffers.
inline bool swapReady=false;
inline bool turnReady=false;
inline bool reverseReady=false;
// At 180 degrees both pixel order and byte order reverse. Load a pair
// of 16-byte blocks at opposite ends before writing either one. A zip
// rotates the five lane-index bits by one. Reversing source order on each
// of five passes complements every index bit, so byte k moves to 31-k.
inline void reverseBlocks(Pixel* left,Pixel* right,unsigned pairs){
    asm volatile(
        "loop %[n],1f\n"
        "ee.vld.128.ip q0,%[a],0\n"
        "ee.vld.128.ip q1,%[b],0\n"
        "ee.vzip.8 q1,q0\n"
        "ee.vzip.8 q0,q1\n"
        "ee.vzip.8 q1,q0\n"
        "ee.vzip.8 q0,q1\n"
        "ee.vzip.8 q1,q0\n"
        "ee.vst.128.ip q1,%[a],16\n"
        "ee.vst.128.ip q0,%[b],-16\n"
        "1:\n"
        : [a] "+&a"(left), [b] "+&a"(right)
        : [n] "a"(pairs) : "memory");
}
inline bool checkReverse(){
    alignas(16) Pixel p[64];
    for(unsigned i=0;i<64;i++)p[i]=Pixel(0x0202u*i+0x0100u);
    reverseBlocks(p+8,p+48,3);
    for(unsigned i=0;i<64;i++){
        Pixel expected=(i<8||i>=56)?Pixel(0x0202u*i+0x0100u):Pixel(0x0202u*(63-i)+1u);
        if(p[i]!=expected)return false;
    }
    return true;
}
// Load eight rows of four RGB565 pixels from a 20-column work strip.
// The 40-byte row pitch guarantees only 8-byte alignment, so load halves.
// Three 16-bit zip stages yield columns A, C, B, D. Interchanging bytes
// leaves those columns in q1, q0, q3, q2, respectively.
template<int step>
inline void turnBlocks(const Pixel* src,Pixel* a,Pixel* b,Pixel* c,Pixel* d,unsigned blocks){
    asm volatile(
        "loop %[count],1f\n"
        "ee.vld.l.64.ip q0,%[src],%[step]\n"
        "ee.vld.h.64.ip q0,%[src],%[step]\n"
        "ee.vld.l.64.ip q1,%[src],%[step]\n"
        "ee.vld.h.64.ip q1,%[src],%[step]\n"
        "ee.vld.l.64.ip q2,%[src],%[step]\n"
        "ee.vld.h.64.ip q2,%[src],%[step]\n"
        "ee.vld.l.64.ip q3,%[src],%[step]\n"
        "ee.vld.h.64.ip q3,%[src],%[step]\n"
        "ee.vzip.16 q0,q2\n"
        "ee.vzip.16 q1,q3\n"
        "ee.vzip.16 q0,q1\n"
        "ee.vzip.16 q2,q3\n"
        "ee.vzip.16 q0,q2\n"
        "ee.vzip.16 q1,q3\n"
        "ee.vunzip.8 q0,q1\n"
        "ee.vzip.8 q1,q0\n"
        "ee.vunzip.8 q2,q3\n"
        "ee.vzip.8 q3,q2\n"
        "ee.vst.128.ip q1,%[a],16\n"
        "ee.vst.128.ip q3,%[b],16\n"
        "ee.vst.128.ip q0,%[c],16\n"
        "ee.vst.128.ip q2,%[d],16\n"
        "1:\n"
        : [src] "+&a"(src), [a] "+&a"(a), [b] "+&a"(b), [c] "+&a"(c), [d] "+&a"(d)
        : [count] "a"(blocks), [step] "i"(step*2)
        : "memory");
}
inline bool checkTurn(){
    alignas(16) Pixel in[columns*16],out[4][16]{};
    for(int i=0;i<columns*16;i++)in[i]=Pixel(1009*i+27);
    // Include a half-vector offset, both row directions, and two iterations.
    turnBlocks<-columns>(in+15*columns+4,out[0],out[1],out[2],out[3],2);
    for(int x=0;x<4;x++)for(int y=0;y<16;y++)
        if(out[x][y]!=__builtin_bswap16(in[(15-y)*columns+4+x]))return false;
    turnBlocks<columns>(in,out[3],out[2],out[1],out[0],2);
    for(int x=0;x<4;x++)for(int y=0;y<16;y++)
        if(out[x][y]!=__builtin_bswap16(in[y*columns+3-x]))return false;
    return true;
}
inline void swapBlocks(Pixel* dst,unsigned blocks){
    const Pixel* src=dst;
    asm volatile(
        "loop %[count],1f\n"
        "ee.vld.128.ip q0,%[src],16\n"
        "ee.vld.128.ip q1,%[src],16\n"
        "ee.vunzip.8 q0,q1\n"
        "ee.vzip.8 q1,q0\n"
        "ee.vst.128.ip q1,%[dst],16\n"
        "ee.vst.128.ip q0,%[dst],16\n"
        "1:\n"
        : [dst] "+&a"(dst), [src] "+&a"(src)
        : [count] "a"(blocks)
        : "memory");
}
#endif
// Call once at boot before starting the two strip workers.
inline bool initSwap(){
#if defined(__XTENSA__) && defined(CONFIG_IDF_TARGET_ESP32S3)
    alignas(16) Pixel check[32];
    swapReady=false;
    for(unsigned i=0;i<32;++i)check[i]=Pixel(i*0x0202u+0x0100u);
    swapBlocks(check,2);
    for(unsigned i=0;i<32;++i)if(check[i]!=Pixel(i*0x0202u+1u))return false;
    swapReady=true;
    turnReady=checkTurn();
    reverseReady=checkReverse();
    return turnReady && reverseReady;
#else
    return false;
#endif
}
// Transpose pairs of rows while packing two RGB565 pixels per word. All
// input is CPU-native endian, all output is in panel wire order.
using Pair=uint32_t __attribute__((may_alias));
inline void pack(Pixel* dst,const Pixel* src,int q){
    Pair* d=reinterpret_cast<Pair*>(dst);
    if(q==0){
#if defined(__XTENSA__) && defined(CONFIG_IDF_TARGET_ESP32S3)
        static_assert(size%16==0,"PIE swaps whole 16-pixel blocks");
        if(swapReady && !(reinterpret_cast<uintptr_t>(dst)&15u)){
            swapBlocks(dst,size/16);
            return;
        }
#endif
        if(reinterpret_cast<uintptr_t>(dst)&3u){
            for(int i=0;i<size;++i)dst[i]=__builtin_bswap16(dst[i]);
            return;
        }
        for(int i=0;i<size/2;i++){
            Pair v=d[i];d[i]=((v&0xff00ffu)<<8)|((v>>8)&0xff00ffu);
        }
    }else if(q==2){
#if defined(__XTENSA__) && defined(CONFIG_IDF_TARGET_ESP32S3)
        if(reverseReady && !(reinterpret_cast<uintptr_t>(dst)&15u)){
            reverseBlocks(dst,dst+size-8,size/16);
            return;
        }
#endif
        for(int i=0,j=size/2-1;i<j;i++,j--){
            Pair a=d[i],b=d[j];
            d[i]=__builtin_bswap32(b);
            d[j]=__builtin_bswap32(a);
        }
    }else{
#if defined(__XTENSA__) && defined(CONFIG_IDF_TARGET_ESP32S3)
        static_assert(columns%4==0&&width%8==0,"whole transpose tiles");
        if(turnReady&&!(reinterpret_cast<uintptr_t>(src)&7u)&&
           !(reinterpret_cast<uintptr_t>(dst)&15u)){
            for(int x=0;x<columns;x+=4){
                if(q==1){
                    Pixel* row=dst+x*width;
                    turnBlocks<-columns>(src+size-columns+x,row,row+width,row+2*width,row+3*width,width/8);
                }else{
                    Pixel* row=dst+(columns-1-x)*width;
                    turnBlocks<columns>(src+x,row,row-width,row-2*width,row-3*width,width/8);
                }
            }
            return;
        }
#endif
        // Read in increasing order within a destination row for q=3.
        // The opposite direction reverses the source before byte packing.
        const int step=q==1?-columns:columns;
        for(int u=0;u<columns;u++){
            int x=q==1?u:columns-1-u;
            const Pixel* line=src+(q==1?size-columns:0)+x;
            for(int v=0;v<width/2;v++){
                const Pixel* p=line+2*v*step;
                *d++=__builtin_bswap32((Pair(p[0])<<16)|p[step]);
            }
        }
    }
}

// Only an unambiguous gravity projection may choose a new top edge.
// The diagonals, a nearly flat display and brief swings retain the last one.
struct Gravity {
    int q=0, pending=0;
    float x=0,y=0,hold=0;
    bool valid=false;
    void cancel(){pending=q;hold=0;}
    bool update(float ax,float ay,float az,float dt,bool allowed){
        float norm=ax*ax+ay*ay+az*az;
        if(!(dt>0&&dt<=.05f&&norm>.65f&&norm<1.46f)){
            cancel();valid=false;return false;
        }
        float k=valid?dt/(dt+.075f):1.f;
        x+=k*(ax-x);y+=k*(ay-y);
        valid=true;
        float a=__builtin_fabsf(x),b=__builtin_fabsf(y);
        if(!allowed||x*x+y*y<.32f*norm||ax*ax+ay*ay<.30f*norm||
           (a<=1.4f*b&&b<=1.4f*a)){
            cancel();return false;
        }
        int candidate=a>b?(x>0?1:3):(y>0?0:2);
        if(candidate==q){cancel();return false;}
        if(candidate!=pending){pending=candidate;hold=0;}
        hold+=dt;
        if(hold<.30f)return false;
        q=pending;hold=0;return true;
    }
};
}
