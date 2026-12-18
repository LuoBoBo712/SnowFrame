
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_err.h"
#endif
#include "frame.h"
#include "../../main/wide_meta.h"
#include "../../main/meili_meta.h"
#include "clock.h"
#ifdef __wasm__
#define memcpy __builtin_memcpy
#else
#include <string.h>
#endif
namespace snow {
static float limit(float x){return x>=-1 && x<=1 ? x : x>1 ? 1.f : x< -1 ? -1.f : 0.f;}
static float axis(float x,float range){
    constexpr float dead=.0061f; // sin(0.35 degrees)
    return limit((x>dead ? x-dead : x< -dead ? x+dead : 0.f)/(range-dead));
}
void Motion::reset(){ *this=Motion{}; }
View Motion::update(Sample s,float dt){
    const float a2=s.ax*s.ax+s.ay*s.ay+s.az*s.az;
    const float g2=s.gx*s.gx+s.gy*s.gy+s.gz*s.gz;
    if(!(dt>0 && dt<=.05f && a2<100 && g2<16000000)){
        if(!ready()) reset();
        return view;
    }
    if(!ready()){
        if(g2>9 || a2<.92f || a2>1.08f || s.ay<.90f){reset(); return view;}
        sum.ax+=s.ax; sum.ay+=s.ay; sum.az+=s.az;
        sum.gx+=s.gx; sum.gy+=s.gy; sum.gz+=s.gz;
        if(++n==100){
            base={sum.ax/n,sum.ay/n,sum.az/n,sum.gx/n,sum.gy/n,sum.gz/n};
            float length=__builtin_sqrtf(base.ax*base.ax+base.ay*base.ay+base.az*base.az);
            base.ax/=length; base.ay/=length; base.az/=length;
            u=base.ax; v=base.ay; w=base.az;
        }
        return view;
    }
    // Predict the up vector in display coordinates with -omega cross up.
    const float rad=dt*.01745329252f;
    const float x=(s.gx-base.gx)*rad,y=(s.gy-base.gy)*rad,z=(s.gz-base.gz)*rad;
    float a=u+z*v-y*w, b=v+x*w-z*u, c=w+y*u-x*v;
    // Complementary correction. Ignore large translational accelerations.
    float k=a2>.85f && a2<1.15f ? dt/(.38f+dt) : 0;
    a+=k*(s.ax-a); b+=k*(s.ay-b); c+=k*(s.az-c);
    float norm=__builtin_sqrtf(a*a+b*b+c*c);
    if(norm>.01f){u=a/norm;v=b/norm;w=c/norm;}
    k=dt/(.031f+dt);
    view.x+=k*(axis(u-base.ax,.309017f)-view.x);
    view.y+=k*(axis(w-base.az,.241922f)-view.y);
    return view;
}

// Packed channels leave five guard bits between each channel. This lets the
// renderer sum subpixel weights in a single 32-bit register without cross-talk.
constexpr unsigned ChannelMask=0x07e0f81fu, Unit=0x00200801u;
static inline unsigned wide(Pixel a){return (a|(unsigned(a)<<16))&ChannelMask;}
static inline Pixel narrow(unsigned sum,int shift){
    unsigned c=((sum+(Unit<<(shift-1)))>>shift)&ChannelMask;
    return Pixel(c|(c>>16));
}
static inline Pixel blend(Pixel a,Pixel b,unsigned t){
    return narrow(wide(a)*(32-t)+wide(b)*t,5);
}
// Precomputed photos. The ESP32 only crossfades palettes and translates sprites.
#include "parallax.inc"
#include "sprites.inc"
#include "well.inc"
#include "direct.inc"
static_assert(sizeof(directData)==3*23*4096);
static const unsigned char* summitCover=nullptr;
// The three cameras share projection geometry, the glass and the worker buffers.
// No card data is read by either DMA producer.
static bool distant=false;
static const Pixel *sceneKeys=keys,*sceneDaily=daily;
static const unsigned *hazeIndex=midCloudIndex,*mistIndex=nearCloudIndex;
static const unsigned char *skyShade=nullptr;
static unsigned swatches=InkCount;
static constexpr int wideSwatches=8192;
constexpr int MidPad=66,NearPad=96,MidSide=612,NearSide=672;
#ifdef ESP_PLATFORM
// Pre-expand each 16-bit swatch once per light change rather than twice per
// output pixel. This uses 16 KiB extra internal memory.
struct Expanded {
    unsigned value;
    void operator=(Pixel p){value=wide(p);}
    operator Pixel()const{return Pixel(value|(value>>16));}
};
static Expanded color[wideSwatches];
#else
static Pixel color[wideSwatches];
#endif
static Pixel skyLight[320];
static unsigned starCoverage=0;
static int rounding(float v){return int(v+(v<0?-.5f:.5f));}

template<typename T, unsigned N> static const T* cacheImage(const T (&src)[N]){
#ifdef ESP_PLATFORM
    void* a=heap_caps_malloc(sizeof(src),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(a){memcpy(a,src,sizeof(src));return static_cast<const T*>(a);}
#endif
    return src;
}
static const Pixel *indices,*haze,*mist,*wallInk,*edgePixels;
static Pixel *backdrop,*ceiling,*floorInk;
static unsigned *corner;
static unsigned char rimHeight[Width];
static Pixel wallHaze;
static Pixel *lightFrames;
static unsigned railDim(Pixel ambient){
    int g=(ambient>>5)&63;
    return g<30 ? (30-g)*2/3 : 0;
}
static const unsigned char* skyMap;
static unsigned cloudInk[64];
static const unsigned* guides;

// Prepare left- and right-neighbour index pairs once, in PSRAM. A single
// sequential 32-bit load then supplies both taps. A missing or transparent
// neighbour repeats the visible texel rather than sampling another layer.
constexpr unsigned nearTexels=sizeof(ink)/sizeof(ink[0]);
constexpr unsigned maxTexels=nearTexels;
static_assert(meiliTexels<=maxTexels && meiliSwatches<=wideSwatches);
static_assert(meili_coverage>=meili_strips+sizeof(strips));
static_assert(meili_ink>=meili_coverage+Planes*PlateWidth);
static_assert(meili_keys>=meili_ink+meiliTexels*sizeof(Pixel));
static_assert(meili_daily>=meili_keys+51*meiliSwatches*sizeof(Pixel));
static_assert(meiliSize==meili_daily+sizeof(daily));
static unsigned Texels=nearTexels;
static_assert(maxTexels>=189465 && Planes==37 && PlateWidth==560);
static unsigned *paired;
static void preparePairs(){
#ifdef ESP_PLATFORM
    if(!paired)paired=static_cast<unsigned*>(heap_caps_malloc(2*maxTexels*sizeof(unsigned),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    ESP_ERROR_CHECK(paired?ESP_OK:ESP_ERR_NO_MEM);
#else
    static unsigned pool[2*maxTexels];
    paired=pool;
#endif
    const int cols=Planes*PlateWidth;
    for(int side=0;side<2;side++){
        unsigned* out=paired+side*Texels;
        for(int j=0;j<cols;j++){
            const unsigned a=guides[j]>>10,z=j+1<cols?guides[j+1]>>10:Texels;
            int k=j+(side?1:-1);
            if(k<0 || k>=cols || j/PlateWidth!=k/PlateWidth)k=j;
            const int first=int(guides[k]>>10),end=k+1<cols?int(guides[k+1]>>10):int(Texels);
            int ref=first+int(guides[j]&1023)-int(guides[k]&1023);
            for(unsigned i=a;i<z;i++,ref++){
                unsigned p=indices[i],q=ref>=first && ref<end?indices[ref]:p;
                out[i]=p|(q<<16);
            }
        }
    }
}
static int date=-1,stamp=-1;
// The rear window is inset by 52 px. Its texels still address the same
// padded southwest sky used by the close-up, with a shadow only at the join.
static inline Pixel skyIndex(int i){
    if(distant){
        unsigned id=skyMap[i];
        // Re-read the fixed far-view shadow only for its nonzero samples.
        return Pixel((id<249?id:skyMap[i+1]) | (id>=249?((id-248)<<13):0));
    }
    int x=i/Height,y=i%Height;
    const auto* at=skyMap+((x+44)*568+y+44);
    const unsigned id=*at;
    if(isMeili){
        // This spatial index only changes when the model changes.
        // Keep a subtle stable ordered dither locked to the rear window.
        int base=id;
        if(id>=160){
            base=at[2]<160?at[2]:at[-2]<160?at[-2]:at[4*568];
            if(base>=160)base=at[-4*568];
            if(base>=160)base=at[7]<160?at[7]:159;
        }
        unsigned hash=unsigned(i)*2654435761u;
        hash^=hash>>13;
        int d=int((hash^(hash>>7))&3)-int((hash>>19)&3);
        base+=d;
        return Pixel((base<0?0:base>159?159:base) | (id>=160?8192:0));
    }
    return id;
}
static inline Pixel skySample(unsigned entry,int i){
    Pixel p=skyLight[entry&255];
    if(distant){
        if((entry>>13)&&skyLight[249])p=blend(p,skyLight[248+(entry>>13)],26);
        if(skyShade[i])p=blend(p,0,skyShade[i]);
    }else if(isMeili&&(entry>>13)&&starCoverage){
        p=blend(p,skyLight[skyMap[(i/Height+44)*568+i%Height+44]],starCoverage);
    }
    const unsigned dim=(entry>>8)&31;
    return dim?blend(p,0,dim):p;
}
static inline Pixel skyAt(int i){return skySample(skyIndex(i),i);}
static void updateSky();
struct CloseCache {
    const Pixel *middle,*front,*mountain;
    const unsigned* columns;
    const unsigned char *sky;
};
static CloseCache closeCache{};
static void startImages(){
    indices=cacheImage(ink);
    guides=cacheImage(strips);
    preparePairs();
    haze=cacheImage(midCloud);
    mist=cacheImage(nearCloud);
    skyMap=cacheImage(sky);
    closeCache={haze,mist,indices,guides,skyMap};
    wallInk=cacheImage(rails);
    edgePixels=cacheImage(rim);
#ifdef ESP_PLATFORM
    backdrop=static_cast<Pixel*>(heap_caps_malloc(Width*Height*2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    ESP_LOGI("gongga","Framed close-up cache: plates=%d sky=%d fog=%d walls=%d freePSRAM=%u KiB",
        indices!=ink,backdrop!=nullptr,haze!=midCloud&&mist!=nearCloud,wallInk!=rails,
        unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)/1024));
#else
    static Pixel data[Width*Height];
    backdrop=data;
#endif
#ifdef ESP_PLATFORM
    ceiling=static_cast<Pixel*>(heap_caps_malloc(2*64*Width*sizeof(Pixel),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    corner=static_cast<unsigned*>(heap_caps_malloc(123*123*sizeof(unsigned),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    lightFrames=static_cast<Pixel*>(heap_caps_malloc(2*wideSwatches*sizeof(Pixel),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    ESP_ERROR_CHECK(ceiling&&corner&&lightFrames?ESP_OK:ESP_ERR_NO_MEM);
#else
    static Pixel roof[2*64*Width],shaded[2*wideSwatches];
    lightFrames=shaded;
    static unsigned curve[123*123];
    corner=curve;
    ceiling=roof;
#endif
    // Inner loops run along y. Store the curve normal and radius together
    // in the same order, instead of taking two widely spaced flash reads.
    for(int i=0;i<123;i++)for(int j=0;j<123;j++){
        int t=j*123+i;
        corner[123*i+j]=(unsigned(radiusCut[t])<<8)|normalX[t];
    }
    floorInk=ceiling+64*Width;
    for(int x=0;x<Width;x++){
        for(int k=0;k<64;k++){
            ceiling[64*x+k]=wallInk[(128+k)*Width+x];
            floorInk[64*x+k]=wallInk[(192+k)*Width+x];
        }
        // Both ends of the glass have contiguous, symmetric coverage.
        int depth=0;
        while(depth<43 && edgePixels[x*86+depth])++depth;
        rimHeight[x]=depth;
    }
    if(backdrop)updateSky();
}

static void updateSky(){
    // Only this padded window can reach the inner opening.
    for(int x=49;x<=430;x++)
        for(int y=42;y<=437;y++){
            int i=x*Height+y;
            int dx=(x<240?x:479-x)-52,dy=(y<240?y:479-y)-52;
            int gap=dx<dy?dx:dy;
            const unsigned dim=gap>=0&&gap<12?(12-gap)*3/2:0;
            backdrop[i]=Pixel(skyIndex(i)|(dim<<8));
        }
}
namespace palette {
#include "lighting.inc"
}
void prepareLight(int day,int second){
    if(date==day&&stamp==second)return;
    palette::prepareLight(day,second);

    for(int i=0;i<(distant?64:16);++i)cloudInk[i]=wide(skyLight[256+i]);
}
static int origin(int pad,float x,float y){
    return (pad+rounding(x))*(Width+2*pad)+pad+rounding(y);
}
int cloudShift(View v,float wind,int& nearby){
    float x=limit(v.x),y=limit(v.y);
    wind=limit(wind);
    nearby=origin(NearPad,-5*x-16*wind,-5*y-4*wind);
    if(distant)return origin(MidPad,-40*x-10*wind,-40*y+2*wind);
    return origin(MidPad,-22*x-12*wind,-22*y+3*wind);
}

static inline void cloudRuns(Pixel* dst,int pitch,const Pixel* src,const unsigned* offsets,
                            int col,int shift,int ylo,int yhi,unsigned cover=32){
    if(ylo>=yhi)return;
    const Pixel* p=src+offsets[col];
    const Pixel* end=src+offsets[col+1];
    while(p<end){
        int top=*p++-shift,stop=*p++-shift;
        if(top>=yhi)return;
        int bottom=stop<yhi?stop:yhi;
        for(int y=top<ylo?ylo:top;y<bottom;y++){
            int v=p[y-top];
            auto& pix=dst[y*pitch];
            unsigned bg=wide(pix);
            pix=narrow((bg<<5)+(cloudInk[v&63]-bg)*(((v>>6)*cover+16)>>5),5);
        }
        p+=stop-top;
    }
}

// A corner normal has only 33 possible horizontal weights. Cache four
// small reciprocal tables once per pose instead of dividing every pixel.
// With N<=601088, d<=2912, N*d<2^32 ensures that ceil(2^32/d) gives
// floor(N/d) exactly when keeping the high word of the product.
struct CornerRatios {
    unsigned table[4][33];
    void prepare(int sx,int sy){
        for(int quadrant=0;quadrant<4;quadrant++){
            int width=47+((quadrant&1)?-sx:sx);
            int height=47+((quadrant&2)?-sy:sy);
            for(int nx=0;nx<=32;nx++)
                table[quadrant][nx]=0xffffffffu/unsigned(nx*width+(32-nx)*height)+1;
        }
    }
};
struct Well {
    int sx,sy;
    int slope[4];
    unsigned dim;
    static int nearer(int x){return x<240 ? x : 479-x;}
    Well(int x,int y,Pixel ambient):sx(x),sy(y){
        // The front lip stays still. The farther opening sweeps across it.
        slope[0]=(128<<8)/(47+x);slope[1]=(128<<8)/(47-x);
        slope[2]=(128<<8)/(47+y);slope[3]=(128<<8)/(47-y);
        dim=railDim(ambient);
    }
    Pixel finish(Pixel p) const {return dim?blend(p,0,dim):p;}
    void __attribute__((noinline)) curve(Pixel* dst,int pitch,int x,int dx,int first,
                                           int stop,const CornerRatios& ratios)const{
        const int right=x>=240,bottom=first>=240;
        const unsigned* scale=ratios.table[2*bottom+right];
        const unsigned* arc=corner+(dx+96)*123+96+nearer(first-sy)-52;
        const Pixel* vertical=wallInk+right*64*Width+first;
        const Pixel* horizontal=(bottom?floorInk:ceiling)+x*64;
        const int step=bottom?-1:1;
        dst+=first*pitch;
        for(int y=first;y<stop;y++,vertical++,dst+=pitch){
            unsigned entry=*arc;
            arc+=step;
            unsigned radius=entry>>8;
            if(!radius){
                int cell=(x-sx)*Height+y-sy;
                *dst=backdrop?skySample(backdrop[cell],cell):behind(x,y);
                continue;
            }
            unsigned nx=entry&255;
            unsigned dist=unsigned((static_cast<unsigned long long>((radius+4)<<9)*scale[nx])>>32);
            int k=dist>=127?0:(127-dist)>>1;
            *dst=finish(blend(vertical[k*Width],horizontal[k],32-nx));
        }
    }
    Pixel __attribute__((noinline)) behind(int x,int y) const {
        int a=x-sx,b=y-sy;
        int dx=nearer(a)-52,dy=nearer(b)-52;
        if(dx<27 && dy<27){
            // Model the continuously curved corner inside the lip.
            unsigned entry=corner[(dx+96)*123+(dy+96)];
            int radius=entry>>8;
            if(radius){
                int lr=x<240?0:1,tb=y<240?2:3;
                int nx=entry&255,ny=32-nx;
                int span=nx*(47+(lr==0?sx:-sx))+ny*(47+(tb==2?sy:-sy));
                int k=127-((radius+4)*512/span);
                k=k<0?0:k>127?127:k;
                return finish(blend(wallInk[(lr*64+(k>>1))*Width+y],(tb==2?ceiling:floorInk)[x*64+(k>>1)],ny));
            }
        }else if(dx<0 || dy<0){
            int lr=x<240?0:1,tb=y<240?2:3;
            int p=(nearer(x)-5)*slope[lr];
            int q=(nearer(y)-5)*slope[tb];
            int k=(p<q?p:q)>>9;
            k=k<0?0:k>63?63:k;
            return finish(p<q?wallInk[(lr*64+k)*Width+y]:(tb==2?ceiling:floorInk)[x*64+k]);
        }
        Pixel col=skyAt(a*Height+b);
        // Ambient occlusion in the recess and a small falloff at the join.
        int gap=dx<dy?dx:dy;
        if(gap<12)col=blend(col,0,(12-gap)*3/2);
        return col;
    }
};

// Cache the projection, never the image. All strips of a frame share
// exactly the same subpixel offsets and clipping limits.
// Keep the close-up scale. Leave 60 px of sky over the neutral summit
// inside the 52 px recess. Translate terrain and clouds, never the well.
constexpr int sceneDrop=45;
constexpr int veilTop=72+sceneDrop;
struct Plane {
    const unsigned *band,*pairs;
    int lo,hi,dy,fy;
    unsigned wx;
    void project(int b,float cx,float cy,int sx){
        const int dx=rounding(cx*b);
        dy=rounding(cy*b);
        const int fx=dx*8-rounding(cx*(8*b));
        fy=dy*8-rounding(cy*(8*b));
        if(!distant&&!isMeili)dy+=sceneDrop;
        pairs=paired+(fx>0?Texels:0);
        wx=fx<0?-fx:fx;
        band=guides+b*PlateWidth+Pad-dx;
        lo=5+(b*(47+sx)+22)/44;
        hi=475-(b*(47-sx)+22)/44;
    }
};
struct Projection {
    View v{};
    float wind=0;
    int sx=0,sy=0,mx=0,my=0,nx=0,ny=0;
    Plane planes[Planes];
    CornerRatios ratios;
    bool valid=false;
    bool current(View pose,float breeze)const{
        return valid&&v.x==pose.x&&v.y==pose.y&&wind==breeze;
    }
    void project(View pose,float breeze){
        v=pose;wind=breeze;
        float cx=limit(v.x),cy=limit(v.y);
        int rx=rounding(cx*44),ry=rounding(cy*44);
        if(!valid||sx!=rx||sy!=ry)ratios.prepare(rx,ry);
        sx=rx;sy=ry;
        int nearIndex,midIndex=cloudShift(v,wind,nearIndex);
        const int drop=distant?0:sceneDrop;
        mx=midIndex/MidSide;my=midIndex%MidSide-drop;
        nx=nearIndex/NearSide;ny=nearIndex%NearSide-drop;
        for(int b=0;b<Planes;b++)planes[b].project(b,cx,cy,sx);
        valid=true;
    }
};
static Projection currentView;
static bool selectScene(bool far,bool east,const unsigned char* payload){
    if((far||east) && (!payload || (reinterpret_cast<__UINTPTR_TYPE__>(payload)&3)))return false;
    if(east && (payload[0]!='M'||payload[1]!='E'||payload[2]!='I'||
       payload[3]!='L'||payload[4]!='I'||payload[5]!='3'||payload[6]!='0'||payload[7]))return false;
    if(far==distant&&east==isMeili)return true;
    if(!indices)startImages();
    if(far){
        indices=reinterpret_cast<const Pixel*>(payload+wide_ink);
        guides=reinterpret_cast<const unsigned*>(payload+wide_strips);
        haze=reinterpret_cast<const Pixel*>(payload+wide_midCloud);
        mist=reinterpret_cast<const Pixel*>(payload+wide_nearCloud);
        hazeIndex=reinterpret_cast<const unsigned*>(payload+wide_midCloudIndex);
        mistIndex=reinterpret_cast<const unsigned*>(payload+wide_nearCloudIndex);
        sceneKeys=reinterpret_cast<const Pixel*>(payload+wide_keys);
        sceneDaily=reinterpret_cast<const Pixel*>(payload+wide_daily);
        swatches=wideSwatches;
        Texels=189465;
        skyMap=payload+wide_sky;
        skyShade=payload+wide_skyDim;
    }else{
        indices=east?reinterpret_cast<const Pixel*>(payload+meili_ink):closeCache.mountain;
        guides=east?reinterpret_cast<const unsigned*>(payload+meili_strips):closeCache.columns;
        Texels=east?meiliTexels:nearTexels;
        summitCover=east?payload+meili_coverage:nullptr;
        haze=closeCache.middle;mist=closeCache.front;
        hazeIndex=midCloudIndex;mistIndex=nearCloudIndex;
        sceneKeys=east?reinterpret_cast<const Pixel*>(payload+meili_keys):keys;
        sceneDaily=east?reinterpret_cast<const Pixel*>(payload+meili_daily):daily;
        swatches=east?meiliSwatches:InkCount;
        skyMap=closeCache.sky;skyShade=nullptr;
    }
    distant=far;
    setSite(east);
    if(backdrop)updateSky();
    preparePairs();
    currentView.valid=false;
    date=stamp=-1;
    return true;
}
bool selectWide(bool far,const unsigned char* payload){return selectScene(far,false,payload);}
bool selectMeili(const unsigned char* payload){return selectScene(false,true,payload);}
void prepareView(View v,float wind){
    if(!indices)startImages();
    if(!currentView.current(v,wind))currentView.project(v,wind);
}

// Adjacent rows reuse the previous horizontally filtered pair. Traverse
// memory forwards even when the contributing vertical tap is below the
// current pixel. Only the nearest row is used at an occlusion boundary.
static inline unsigned tap(unsigned i){
#ifdef ESP_PLATFORM
    return color[i].value;
#else
    return wide(color[i]);
#endif
}
static inline unsigned horizontal(unsigned pair,unsigned wx){
    const unsigned a=tap(pair&65535),b=tap(pair>>16);
    const unsigned h=(a<<3)+(b-a)*wx;
    return ((h+Unit)>>1)&0x1fe3f87fu;
}
static void __attribute__((noinline)) filterSpan(Pixel* dst,int pitch,unsigned offset,int n,const Plane& plane){
    const unsigned wx=plane.wx;
    const int fy=plane.fy;
    const unsigned wy=fy>0?8-fy:-fy;
    if(!wx){
        const Pixel* src=indices+offset;
        if(!fy){
            for(int i=0;i<n;i++)dst[i*pitch]=color[src[i]];
            return;
        }
        unsigned prev=tap(src[0]);
        if(fy<0){dst[0]=color[src[0]];dst+=pitch;}
        for(int i=1;i<n;i++,dst+=pitch){
            unsigned c=tap(src[i]);
            *dst=narrow((c<<3)+(prev-c)*wy,3);
            prev=c;
        }
        if(fy>0)*dst=color[src[n-1]];
        return;
    }
    const unsigned* src=plane.pairs+offset;
    if(!fy){
        for(int i=0;i<n;i++){
            const unsigned p=src[i],a=tap(p&65535),b=tap(p>>16);
            dst[i*pitch]=narrow((a<<3)+(b-a)*wx,3);
        }
        return;
    }
    unsigned prev=horizontal(src[0],wx);
    if(fy<0){dst[0]=narrow(prev,2);dst+=pitch;}
    for(int i=1;i<n;i++,dst+=pitch){
        unsigned c=horizontal(src[i],wx);
        *dst=narrow((c<<3)+(prev-c)*wy,5);
        prev=c;
    }
    if(fy>0)*dst=narrow(prev,2);
}
template<int rows>
static inline void glassEnds(Pixel* dst,int x,int pitch){
    const auto* lip=edgePixels+x*86;
    for(int y=0;y<rimHeight[x];++y){
        dst[y*pitch]=lip[y];
        if(479-y<rows)dst[(479-y)*pitch]=lip[85-y];
    }
}
void paintGlass(Pixel* pixels,int first,int width){
    if(!edgePixels||!pixels||first<0||first>=Width||width<1||width>Width-first)return;
    for(int i=0;i<width;i++){
        const int x=first+i;
        Pixel* dst=pixels+i;
        if(x<5 || x>=475){
            const auto* rail=edges+(x<5?x:x-470)*Height;
            for(int y=0;y<Height;y++)dst[y*width]=rail[y];
        }else glassEnds<Height>(dst,x,width);
    }
}

// Fade only the cut against a side of the recessed frame. The first pass
// already resolved the 37 plates. Keep every interior texel and sky pixel.
struct SideCut {
    static constexpr int side=12;
    int edge,stop,dir;
    const short* profile;
    SideCut(const short* h,int outward):edge(*h),stop(*h),dir(outward),profile(h){
        // Reject gently sloping terrain. A vertical step of the cut can
        // extend for hundreds of rows, but only 12 columns blend inwards.
        if(dir)for(int d=1;d<=side;++d){
            int end=h[d*dir]-d;
            if(end>edge+4&&end>stop)stop=end;
        }
    }
    void restore(Pixel* dst,int pitch,const Pixel* rock,int rows)const{
        if(stop<=edge)return;
        // Approximate distance from the cut by walking the y profile
        // outwards. Each step is a run, never a per-pixel neighbour search.
        static constexpr unsigned char coverage[]={0,1,2,4,7,10,14,18,22,25,28,30,31};
        int y=edge;
        for(int d=1;d<=side;d++){
            int end=profile[d*dir]-d;
            if(end<=edge+4)continue;
            if(end>rows)end=rows;
            int alpha=coverage[d];
            for(;y<end;++y){
                Pixel& p=dst[y*pitch];
                p=blend(p,rock[y-edge],alpha);
            }
        }
    }
};
template<int rows>
static bool drawColumns(Pixel *pixels,int firstX,int count,const Projection& state,bool fog){
    const Well well(state.sx,state.sy,wallHaze);
    const int mx=state.mx,my=state.my,nx=state.nx,ny=state.ny;
    // Each source is an offline photograph with transparent sky. Adjacent
    // photos differ by at most one pixel of travel on either axis. Clip
    // against the closest opaque silhouette, including its newly exposed edge.
    static_assert(rows==Height || rows<=460, "lower rail visible below this cutoff");
    constexpr int batch=20;
    short profile[batch+2*SideCut::side],cuts[4][batch];
    short* edgesY=profile+SideCut::side;
    unsigned short skyline[batch]={};
    Pixel overlap[Height];
    const int sideL=5+((Planes-1)*(47+well.sx)+22)/44+SideCut::side;
    const int sideR=475-((Planes-1)*(47-well.sx)+22)/44-SideCut::side;
    for(int leftCol=0;leftCol<count;leftCol+=batch){
        int n=count-leftCol<batch?count-leftCol:batch;
        int x0=firstX+leftCol;
        // Include the same halo at DMA strip boundaries as inside a strip.
        int first=x0<sideL?-SideCut::side:0;
        int last=n+(x0+n>sideR?SideCut::side:0);
        for(int i=first;i<last;i++)edgesY[i]=Height;
        for(int b=0;b<Planes;b++){
            const auto& plane=state.planes[b];
            const auto* band=plane.band+x0;
            const int dy=plane.dy;
            const int lo=plane.lo-x0,hi=plane.hi-x0;
            auto extend=[&](int begin,int end){
                for(int i=begin;i<end;i++){
                    int top=(band[i]&1023)+dy;
                    if(top<edgesY[i])edgesY[i]=top;
                }
            };
            extend(lo>first?lo:first,hi<0?hi:0);
            extend(lo>n?lo:n,hi<last?hi:last);
            for(int i=lo>0?lo:0;i<n&&i<hi;i++){
                unsigned entry=band[i];
                int top=(entry&1023)+dy;
                int len=edgesY[i]-top;
                if(len<=0)continue;
                edgesY[i]=top;
                // Keep only the nearest visible skyline per column. Compute
                // coverage once at the final contour, never inside the massif.
                if(isMeili)skyline[i]=static_cast<unsigned short>(band+i-guides);
                unsigned off=entry>>10;
#ifndef ESP_PLATFORM
                const auto next=b==Planes-1 && band+i==guides+Planes*PlateWidth-1 ?
                    Texels:band[i+1]>>10;
                if(top<0||off+len>next)__builtin_trap();
#endif
                // Keep the complete cut profile. Only skip samples behind
                // the opaque footer, retaining a tap for the final visible row.
                if constexpr(rows<Height){
                    if(top>=rows)continue;
                    if(len>rows+1-top)len=rows+1-top;
                }
                auto* out=pixels+top*count+leftCol+i;
                filterSpan(out,count,off,len,plane);
            }
            // Keep the four depth masks from the close view after clipping
            // each depth range to the opening of the well.
            if(fog&&!distant&&(b==16||b==20||b==23||b==26)){
                short* c=cuts[b==16?0:b==20?1:b==23?2:3];
                for(int i=0;i<n;i++)c[i]=edgesY[i]<rows?edgesY[i]:rows;
            }
        }
        for(int col=leftCol;col<leftCol+n;col++){
            int x=firstX+col;
            Pixel* dst=pixels+col;
            if(x<5||x>=475){
                const auto* rail=edges+(x<5?x:x-470)*Height;
                for(int y=0;y<rows;y++)dst[y*count]=rail[y];
                continue;
            }

            const int i=col-leftCol;
            const SideCut outline(edgesY+i,x<sideL?-1:x>=sideR?1:0);
            int edge=outline.stop<rows?outline.stop:rows;
            int a=x-well.sx;
            int left=Well::nearer(a)-52;
            // For the two side walls, blend clouds into the rock first.
            // The silhouette then feathers both against the same wall.
            const auto veil=[&](int begin){
                int start=begin<veilTop?veilTop:begin;
                if(start>=rows)return;
                for(int k=3;k>=0;k--){
                    int stop=cuts[k][i];
                    if(stop>start){
                        cloudRuns(dst,count,haze,midCloudIndex,mx+x,my,start,stop,(isMeili?4:8)*(k+1));
                        start=stop;
                    }
                }
                cloudRuns(dst,count,mist,nearCloudIndex,nx+x,ny,begin<veilTop?veilTop:begin,rows,isMeili?14:32);
            };
            const bool clipped=left<0&&x<=300;
            if(fog&&distant&&clipped)cloudRuns(dst,count,mist,mistIndex,nx+x,ny,outline.edge,rows);
            if(fog&&!distant&&left<0)veil(outline.edge);
            for(int j=outline.edge;j<edge;++j)overlap[j-outline.edge]=dst[j*count];
            // Deal with only the curved corners in the full material shader.
            int top=well.sy+(left>=27?52:79);
            int stop=well.sy+401;
            if(top>edge)top=edge;
            if(stop>edge)stop=edge;
            if(left>=27){
                const auto* roof=ceiling+x*64;
                int k=0;
                for(int j=5;j<top;j++,k+=well.slope[2])dst[j*count]=well.finish(roof[k>>9]);
            }else if(top>5){
                well.curve(dst,count,x,left,5,top,state.ratios);
            }
            if(stop>top){
                if(left<0){
                    const int lr=x<240?0:1;
                    int k=(Well::nearer(x)-5)*well.slope[lr]>>9;
                    const Pixel* rail=wallInk+(64*lr+k)*Width;
                    for(int j=top;j<stop;j++)dst[j*count]=well.finish(rail[j]);
                }else if(backdrop){
                    const Pixel* line=backdrop+a*Height+top-well.sy;
                    const int first=a*Height+top-well.sy;
                    for(int j=top;j<stop;j++)dst[j*count]=skySample(line[j-top],first+j-top);
                }else{
                    for(int j=top;j<stop;j++)dst[j*count]=well.behind(x,j);
                }
            }
            if(stop<edge){
                if(left<27)well.curve(dst,count,x,left,stop,edge,state.ratios);
                else for(int j=stop;j<edge;j++)dst[j*count]=well.behind(x,j);
            }
            const int inner=well.sy+52;
            if(fog&&distant&&left>=0&&inner<edge)
                cloudRuns(dst,count,haze,hazeIndex,mx+x,my,inner,edge);
            if(isMeili && edge==outline.edge && edge>5 && edge<rows && edge<400){
                // The foreground row and the sky/well above it are already
                // rendered. Integrate subpixel area from the offline ray grid.
                unsigned j=skyline[i];
                unsigned c=summitCover[j];
                int frac=state.planes[j/PlateWidth].fy;
                int amount=int(c)+4*frac;
                Pixel* topPixel=dst+edge*count;
                Pixel air=topPixel[-count],peak=*topPixel;
                if(amount<0){
                    *topPixel=air;
                    if(edge+1<rows) topPixel[count]=blend(topPixel[count],air,unsigned(-amount));
                }else if(amount>32) topPixel[-count]=blend(air,peak,unsigned(amount-32));
                else *topPixel=blend(air,peak,unsigned(amount));
            }
            outline.restore(dst,count,overlap,rows);
            edge=outline.edge;
            if(fog&&distant&&!clipped)cloudRuns(dst,count,mist,mistIndex,nx+x,ny,edge<inner?edge:inner,rows);
            if(fog&&!distant&&left>=0)veil(inner);
            // The front of the base is just behind the glass. Looking down
            // opens a narrow view of the lower reveal and its contact shadow.
            const int base=475-((47-well.sy)*6+22)/44;
            if(edge<475){
                static constexpr unsigned char shadow[]={0,17,14,11,8,5,3,2,1};
                for(int j=1;j<=8 && j<=base-edge;j++){
                    if(base-j>=rows)continue;
                    Pixel& p=dst[(base-j)*count];
                    p=blend(p,0,shadow[j]);
                }
                if constexpr(rows==Height){
                    if(left>=27){
                        // The straight lower wall is sampled at just one angle.
                        // The first three concealed rows share its contact shadow.
                        const Pixel* rail=floorInk+x*64;
                        const int step=well.slope[3];
                        for(int j=1;j<=3&&j<=base-edge;j++){
                            Pixel& p=dst[(base-j)*count];
                            const int k=((474-base+j)*step)>>9;
                            p=blend(p,well.finish(rail[k]),j==1?23:j==2?11:3);
                        }
                        for(int j=474,k=0;j>=base;j--,k+=step)
                            dst[j*count]=well.finish(rail[k>>9]);
                    }else{
                        for(int j=1;j<=3&&j<=base-edge;j++){
                            Pixel& p=dst[(base-j)*count];
                            p=blend(p,well.behind(x,base-j),j==1?23:j==2?11:3);
                        }
                        if(base<475)well.curve(dst,count,x,left,base,475,state.ratios);
                    }
                }
            }
            glassEnds<rows>(dst,x,count);
        }
    }
    return true;
}
static bool __attribute__((noinline)) standalone(Pixel* pixels,int firstX,int count,View v,float wind,bool fog){
    Projection local;
    local.project(v,wind);
    return drawColumns<Height>(pixels,firstX,count,local,fog);
}
bool renderColumns(Pixel* pixels,int firstX,int count,View v,float wind,bool fog,int second,int day,Cache*,bool footer){
    if(!pixels||firstX<0||firstX>=Width||count<=0||count>Width-firstX)return false;
    if(date!=day||stamp!=second)prepareLight(day,second);
    if(currentView.current(v,wind)){
        if(footer)return drawColumns<weatherFooter>(pixels,firstX,count,currentView,fog);
        return drawColumns<Height>(pixels,firstX,count,currentView,fog);
    }
    return standalone(pixels,firstX,count,v,wind,fog);
}
void render(Pixel *pixels,View v,float wind,bool fog,int second,int day){
    renderColumns(pixels,0,Width,v,wind,fog,second,day);
}
}
