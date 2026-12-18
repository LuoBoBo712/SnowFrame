#include "settings.h"
#include "contact.h"
#include "music.h"
#include "gallery.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <initializer_list>
#ifdef SETTINGS_TEST
#include "settings_host.h"
#include "gallery_host.h"
#else
#include "provision.h"
#include "esp_timer.h"
#include "nvs.h"
#endif
namespace prefs {
namespace {
// The sensor task is the sole writer to intent after initialization. No
// callback, network request, flash access or blocking lock on the I2C path.
constexpr unsigned Auto=256, Menu=512, Toggle=1024, Default=Auto|55, Stored=Auto|255;
constexpr unsigned Player=2048,DemoPage=4096,Mountains=8192;
constexpr unsigned Sides=DemoPage|Mountains,Pages=Menu|Player|Sides;
constexpr int lo=5, start=45, end=435, sliderY=166;
std::atomic<unsigned> intent{Default};
std::atomic<bool> enabled{false};
board::Contact finger;
Action event=Action::None;
bool clockOpen=false,firstTap=false,toggled=false;
unsigned lastTap=0,lastToggle=0;
constexpr int playY=331,prevX=111,nextX=369,volumeY=423,volumeLeft=93,volumeRight=355;
using State=music::State;
using Cmd=music::Command;
// Single producer on the sensor task. Only the main renderer speaks to the
// player. Stop takes priority over all pending input, even a previous tap.
enum Request:unsigned {Idle,Start,Pause,Prev,Next,Refresh,Close,Volume=100};
std::atomic<unsigned> key{Idle},displayToken{0};
std::atomic<bool> closePending{false};
music::Status track{};
unsigned generation=0;
bool armed=false,confirmed=false;
unsigned candidate=Idle,pressedToken=0;
int previousLevel=-1;
bool playable(State s){return s==State::Ready||s==State::Playing||s==State::Paused;}
bool retry(State s){return s==State::NoCard||s==State::Empty||s==State::Error;}
bool inside(int x,int y,int cx,int r){
    const int dx=x-cx,dy=y-playY;
    return dx*dx+dy*dy<=r*r;
}
unsigned hit(int x,int y,State s){
    if(x>=371 && y<77)return Close;
    if(y>=volumeY-28 && y<=volumeY+28 && x>=volumeLeft-14 && x<=volumeRight+14)return Volume;
    if(retry(s) && x>=151 && x<=329 && y>=302 && y<=360)return Refresh;
    if(!playable(s))return Idle;
    if(inside(x,y,240,39))return s==State::Playing?Pause:Start;
    if(inside(x,y,prevX,37))return Prev;
    if(inside(x,y,nextX,37))return Next;
    return Idle;
}
void musicTouch(unsigned now,bool valid,bool active,bool multiple,int x,int y,
                bool wasDown,board::Contact::Result gesture){
    if(!armed){
        // A continuing swipe or a brief missing packet can never press a key.
        if(!finger.down && now-finger.seen>=240 && displayToken.load())armed=true;
        return;
    }
    if(valid && multiple){candidate=Idle;return;}
    if(valid && active && !finger.blocked){
        if(!wasDown){
            pressedToken=displayToken.load();
            candidate=hit(x,y,State(pressedToken&255));
            confirmed=false;
            previousLevel=-1;
        }
        if(candidate==Volume){
            int pos=x<volumeLeft?volumeLeft:(x>volumeRight?volumeRight:x);
            constexpr int span=volumeRight-volumeLeft;
            int level=((pos-volumeLeft)*100+span/2)/span;
            if(level!=previousLevel)key.store(Volume+level);
            previousLevel=level;
        }else{
            int dx=x-finger.x0,dy=y-finger.y0;
            if(dx*dx+dy*dy>14*14 || hit(x,y,State(pressedToken&255))!=candidate)candidate=Idle;
            if(!wasDown)return;
            confirmed=true;
        }
    }
    if(valid && !active && wasDown)confirmed=true;
    if(finger.down)return;
    const unsigned action=candidate;
    candidate=Idle;
    if(gesture!=board::Contact::Tap || action==Idle || action==Volume)return;
    if(action==Close){
        key.store(Idle);
        intent.fetch_and(~Player);
        closePending.store(true);
        armed=false;
        return;
    }
    if(!pressedToken || displayToken.load()!=pressedToken)return;
    // A lone, unconfirmed point followed by silence is insufficient to start.
    if(action==Start && !confirmed)return;
    key.store((pressedToken<<8)|action);
}
bool top(int x,int y){return x>=115 && x<365 && y<=90;}
void enter(unsigned flags,unsigned page=Menu){
    intent.store(flags|page);
    finger.blocked=true;
    firstTap=false;
    event=Action::Open;
}
// Any point on the mountain can start a horizontal drag. Requiring a
// clear horizontal component keeps the top/bottom gestures independent.
bool horizontal(unsigned now,bool valid,bool active,bool multi,int x,int y){
    if(!valid || !active || multi || finger.blocked || now-finger.start>=1200)return false;
    int distance=__builtin_abs(x-finger.x0);
    return distance>=72 && distance>=2*__builtin_abs(y-finger.y0);
}
// Row order also determines the thumbnail order in tests/gallery_assets.py.
enum MountainRow {Meili,NearPeak,Wide,Rows};
gallery::Card rowStorage(int row,const gallery::Status& s){
    return row==Meili?s.meiliCard:row==Wide?s.card:gallery::Card::Ready;
}
constexpr int cardTop=80, cardStep=112, cardHeight=104;
constexpr int switchTop=280, switchHeight=118;
void sideTouch(unsigned flags,board::Contact::Result g,bool swipe,int dx){
    const bool lighting=flags&DemoPage;
    bool back=swipe&&(lighting ? dx<0 : dx>0);
    if(!back && g!=board::Contact::Tap)return;
    const int x=finger.x0,y=finger.y0;
    if(!back && !(x>=371 && y<77)){
        if(x<28 || x>=452)return;
        auto s=gallery::status();
        if(lighting){
            if(y<switchTop || y>=switchTop+switchHeight)return;
            gallery::setDemo(!s.demo);
        }else{
            if(y<cardTop)return;
            int row=(y-cardTop)/cardStep;
            if(row>=Rows || (y-cardTop)%cardStep>=cardHeight)return;
            if(rowStorage(row,s)!=gallery::Card::Ready)return;
            // Even an already visible fallback can become the saved choice.
            if(row==Meili)gallery::selectMeili();
            else gallery::select(row==Wide);
        }
    }
    if(back)finger.blocked=true;
    intent.store(flags&~Sides);
}
// The renderer samples this state once before handing strips to the worker.
unsigned view=Default,rev=0,lastSaved=Default,autoPct=55;
bool saveError=false,nvsOK=false,pending=false;
int64_t due=0;
provision::Status status{};
gallery::Status galleryView{};
bool same(const provision::Status& a,const provision::Status& b){
    if(a.connected!=b.connected || a.synced!=b.synced || a.active!=b.active)return false;
    return !a.active || (a.seconds==b.seconds && !std::strncmp(a.ap,b.ap,sizeof a.ap)
                          && !std::strncmp(a.code,b.code,sizeof a.code));
}
void updatePlayer(unsigned next){
    const bool closing=closePending.exchange(false);
    if(closing){
        key.store(Idle);
        displayToken.store(0);
        music::post(Cmd::Stop);
    }
    if(!(next&Player))return;
    auto s=music::status();
    s.title[sizeof s.title-1]=s.format[sizeof s.format-1]=0;
    const bool entering=!(view&Player);
    const bool changed=entering || track.state!=s.state || track.index!=s.index ||
        track.count!=s.count || std::strcmp(track.title,s.title) || std::strcmp(track.format,s.format);
    if(changed || track.volume!=s.volume || track.elapsed!=s.elapsed || track.duration!=s.duration){
        track=s;++rev;
    }
    if(changed){
        generation=(generation%65535)+1;
        displayToken.store((generation<<8)|unsigned(s.state));
    }
    const unsigned pendingKey=key.exchange(Idle);
    if(entering){
        if(s.state==State::Empty||s.state==State::NoCard)music::post(Cmd::Rescan);
        return;
    }
    if(!pendingKey || closing || !(intent.load()&Player))return;
    const unsigned op=pendingKey&255;
    if(op>=Volume){music::post(Cmd::Volume,int(op-Volume));return;}
    if((pendingKey>>8)!=displayToken.load())return;
    if(op==Refresh && retry(s.state))music::post(Cmd::Rescan);
    if(!playable(s.state) || s.count<=0)return;
    if(op==Prev && s.count>1)music::post(Cmd::Previous);
    if(op==Next && s.count>1)music::post(Cmd::Next);
    if((op==Start && s.state!=State::Playing) || (op==Pause && s.state==State::Playing))
        music::post(Cmd::PlayPause,op==Start?1:0);
}
}
void init(bool storage){
    nvsOK=storage;
    unsigned value=Default;
    nvs_handle_t h;
    if(storage && nvs_open("snow",NVS_READONLY,&h)==ESP_OK){
        uint16_t v=0;
        if(nvs_get_u16(h,"display",&v)==ESP_OK && v<=Stored && (v&255)>=lo && (v&255)<=100)
            value=v;
        nvs_close(h);
    }
    lastSaved=view=value;
    pending=false;saveError=!storage;
    intent.store(value);
    enabled.store(true);
}
void cancelTouch(){
    finger={};event=Action::None;firstTap=false;
    candidate=Idle;armed=confirmed=false;pressedToken=0;
}
bool touching(){return finger.down;}
bool canPreview(){return !finger.down && !(intent.load()&Pages);}
bool poll(unsigned now){return finger.poll(now);}
void clockShown(bool shown){clockOpen=shown;}
Action action(){return event;}
void sample(unsigned now,bool valid,bool active,bool multi,int x,int y){
    event=Action::None;
    if(!enabled.load())return;
    unsigned flags=intent.load();
    const bool wasDown=finger.down;
    const auto g=finger.step(now,valid,active,multi,x,y);
    if(flags&Player){musicTouch(now,valid,active,multi,x,y,wasDown,g);return;}
    const int x0=finger.x0,y0=finger.y0;
    if(firstTap && now-lastTap>535)firstTap=false;
    const bool swipe=horizontal(now,valid,active,multi,x,y);
    if(flags&Sides){
        sideTouch(flags,g,swipe,x-x0);
        return;
    }
    if(!(flags&Menu)){
        // Start near the top, require a predominantly downward gesture.
        if(valid && active && !multi && !finger.blocked && y0<=92 && y-y0>=65 &&
                y-y0>__builtin_abs(x-x0) && now-finger.start<1200){
            enter(flags);
        }else if(valid && active && !multi && !finger.blocked && y0>=388 && y0-y>=65 &&
                y0-y>__builtin_abs(x-x0) && now-finger.start<1200){
            armed=false;candidate=Idle;firstTap=false;finger.blocked=true;
            intent.store(flags|Player);
            event=Action::Open;
        }else if(swipe){
            enter(flags,x>x0?DemoPage:Mountains);
        }else if(g==board::Contact::Center){
            firstTap=false;event=Action::Center;
        }else if(g==board::Contact::Tap){
            if((clockOpen && x0>=364 && y0<=101) || (top(x0,y0)&&firstTap)){
                enter(flags);
            }else{
                firstTap=top(x0,y0);lastTap=now;
                event=Action::Tap;
            }
        }
        return;
    }
    if(valid && active && !multi && !finger.blocked && y0>=sliderY-29 && y0<=sliderY+31){
        int pos=x<start?start:(x>end?end:x);
        unsigned pct=lo+((pos-start)*(100-lo)+(end-start)/2)/(end-start);
        intent.store((flags&~Stored)|pct);
        return;
    }
    if(g!=board::Contact::Tap)return;
    if(x0>=371 && y0<77){
        flags&=~Menu;
    }else if(y0>=79 && y0<=134 && x0>=234 && x0<=462){
        if(x0<346)flags|=Auto;
        else flags&=~Auto;
    }else if(y0>=210 && y0<=277 && x0>=277 && x0<=465 &&
             (!toggled || now-lastToggle>900)){
        flags^=Toggle;lastToggle=now;toggled=true;
    }
    intent.store(flags);
}
void service(){
    unsigned next=intent.load();
    updatePlayer(next);
    if(next&Sides){
        auto s=gallery::status();
        if(s.demo!=galleryView.demo||s.far!=galleryView.far||s.meili!=galleryView.meili||
           s.card!=galleryView.card||s.meiliCard!=galleryView.meiliCard){
            galleryView=s;
            ++rev;
        }
    }
    int64_t t=esp_timer_get_time();
    if((next^view)&Toggle)provision::toggle();
    if((next^view)&Stored){
        pending=(next&Stored)!=lastSaved;
        due=t+850000;
        if(nvsOK)saveError=false;
    }
    if(next!=view){view=next;++rev;}
    if(pending && t>=due && nvsOK){
        // A single packed value keeps the mode and the last manual setting
        // together. Never erase other data on an NVS failure.
        nvs_handle_t h;
        bool ok=false;
        if(nvs_open("snow",NVS_READWRITE,&h)==ESP_OK){
            ok=nvs_set_u16(h,"display",uint16_t(view&Stored))==ESP_OK && nvs_commit(h)==ESP_OK;
            nvs_close(h);
        }
        pending=false;
        if(ok)lastSaved=view&Stored;
        saveError=!ok;++rev;
    }
    if(view&Menu){
        auto s=provision::status();
        if(!same(status,s)){status=s;++rev;}
    }else if(status.active){
        status={};
    }
}
bool visible(){return (view&Pages)!=0;}
unsigned revision(){return rev;}
int brightness(int automatic){
    if(view&Auto){
        const int val=automatic<13?13:(automatic>255?255:automatic);
        unsigned pct=(val*100+127)/255;
        if(pct!=autoPct){autoPct=pct;if(visible())++rev;}
        return val;
    }
    return int((view&255)*255+50)/100;
}

namespace {
using snow::Pixel;
struct Letter {unsigned key,offset; unsigned char w,h; signed char x,y; unsigned char adv;};
#include "settings_font.inc"
#include "gallery_assets.inc"
constexpr Pixel rgb(unsigned v){return Pixel(((v>>8)&0xf800)|((v>>5)&0x7e0)|((v>>3)&31));}
constexpr Pixel bg=rgb(0x071320),fg=rgb(0xf5f8ff),muted=rgb(0xabbfd3),
    muted2=rgb(0x84a2bf),card=rgb(0x102336),rail=rgb(0x344b60),accent=rgb(0xffc176),
    blue=rgb(0x9fd3ff),mint=rgb(0x76e7bc),ink=rgb(0x0c2030);
Pixel over(Pixel p,Pixel c,unsigned a){
    constexpr unsigned mask=0x07e0f81f;
    unsigned x=(p|(unsigned(p)<<16))&mask,y=(c|(unsigned(c)<<16))&mask;
    unsigned v=((x*(32-a)+y*a)>>5)&mask;
    return Pixel(v|(v>>16));
}
const Letter* find(unsigned key,bool required=true,const unsigned char** data=nullptr){
    int l=0,r=sizeof(glyphs)/sizeof(*glyphs);
    while(l<r){
        int m=(l+r)/2;
        if(glyphs[m].key==key)return glyphs+m;
        if(glyphs[m].key<key)l=m+1;else r=m;
    }
    if(data){
        l=0;r=sizeof(galleryGlyphs)/sizeof(*galleryGlyphs);
        while(l<r){
            int m=(l+r)/2;
            if(galleryGlyphs[m].key==key){*data=galleryMasks;return galleryGlyphs+m;}
            if(galleryGlyphs[m].key<key)l=m+1;else r=m;
        }
    }
#ifdef SETTINGS_TEST
    if(required){
        std::fprintf(stderr,"Missing settings glyph U+%04x at %u px\n",key&65535,key>>16);
        std::abort();
    }
#else
    (void)required;
#endif
    return nullptr;
}
struct Canvas {
    Pixel *buf;
    int left,width;
    Pixel& at(int x,int y){return buf[y*width+x-left];}
    void box(int x,int y,int w,int h,int r,Pixel color){
        if(x>=left+width || x+w<=left)return;
        const int a=x<left?left:x,b=x+w>left+width?left+width:x+w;
        for(int j=y;j<y+h;++j){
            int dy=(j<y+r)?2*(y+r-j)-1:(j>=y+h-r?2*(j-(y+h-r))+1:0);
            for(int i=a;i<b;++i){
                Pixel& p=at(i,j);
                int dx=(i<x+r)?2*(x+r-i)-1:(i>=x+w-r?2*(i-(x+w-r))+1:0);
                if(!dy||!dx){p=color;continue;}
                int q=(2*r+1)*(2*r+1)-dx*dx-dy*dy;
                if(q>0)p=q>=8*r?color:over(p,color,4*q/r);
            }
        }
    }
    void dot(int x,int y,int r,Pixel c){box(x-r,y-r,2*r,2*r,r,c);}
    int text(const char *s,int font,int x,int cy,Pixel color,bool draw=true){
        const unsigned char* t=reinterpret_cast<const unsigned char*>(s);
        while(*t){
            unsigned cp=*t++;
            if(cp>=224 && t[0] && t[1]){
                cp=((cp&15)<<12)|((t[0]&63)<<6)|(t[1]&63);t+=2;
            }else if(cp>=192 && *t)cp=((cp&31)<<6)|(*t++&63);
            const unsigned char* data=masks;
            const Letter* g=find(cp+font*65536u,true,&data);
            if(!g)continue;
            const int xx=x+g->x,yy=cy+font*3/8+g->y;
            x+=g->adv;
            if(!draw || xx>=left+width || xx+g->w<=left)continue;
            int a=xx<left?left-xx:0,b=xx+g->w>left+width?left+width-xx:g->w;
            for(int j=0;j<g->h;++j)for(int i=a;i<b;++i){
                const int k=j*g->w+i;
                unsigned v=data[g->offset+(k>>1)];
                unsigned alpha=(k&1?v&15:v>>4);
                if(!alpha)continue;
                Pixel& p=at(xx+i,yy+j);
                p=alpha==15?color:over(p,color,(alpha*32+7)/15);
            }
        }
        return x;
    }
    void center(const char*s,int size,int x,int y,Pixel c){
        text(s,size,x-text(s,size,0,0,c,false)/2,y,c);
    }
    void radial(int x,int y,int distance,int diag,int r,Pixel c){
        for(int sign:{-1,1}){
            dot(x+sign*distance,y,r,c);dot(x,y+sign*distance,r,c);
            dot(x+sign*diag,y+diag,r,c);dot(x+sign*diag,y-diag,r,c);
        }
    }
    void gear(){
        dot(421,53,28,ink);
        radial(421,53,14,10,4,fg);
        dot(421,53,14,fg);dot(421,53,7,ink);
    }
    void closeButton(){
        dot(422,46,26,card);
        for(int t=-9;t<=9;++t){dot(422+t,46+t,2,fg);dot(422+t,46-t,2,fg);}
    }
    void heading(){
        text("设置",31,36,46,fg);
        closeButton();
        if(saveError)center("亮度保存失败",20,248,46,accent);
    }
    void lighting(){
        bool automatic=view&Auto;
        int pct=automatic?int(autoPct):int(view&255);
        char level[8];std::snprintf(level,sizeof level,"%d%%",pct);
        radial(49,107,15,11,2,accent);dot(49,107,9,accent);
        text("亮度",22,78,107,fg);
        text(level,26,137,107,accent);
        box(238,81,212,52,26,card);
        box(automatic?242:346,85,100,44,22,automatic?blue:accent);
        center("自动",20,292,107,automatic?ink:muted);
        center("手动",20,396,107,automatic?muted:ink);
        int knob=start+(pct-lo)*(end-start)/(100-lo);
        box(start-6,sliderY-6,end-start+12,12,6,rail);
        box(start-6,sliderY-6,knob-start+12,12,6,accent);
        dot(knob,sliderY,16,ink);dot(knob,sliderY,14,fg);
        box(32,199,416,1,0,rail);
    }
    void cover(){
        // Tiny, original sunrise print. Integer coordinates keep the draw
        // independent of the simultaneous worker's stripe boundaries.
        if(left>=160 || left+width<=34)return;
        constexpr int sz=126;
        constexpr int mountains[]={89,79,74,77,68,59,54,44,39,48,62,66,75,78,76,85,91};
        for(int i=left;i<left+width;++i){
            int u=i-34;
            if(u<0||u>=sz)continue;
            int d=u<sz/2?u:sz-1-u;
            int seg=u>>3,frac=u&7;
            int ridge=(mountains[seg]*(8-frac)+mountains[seg+1]*frac+4)/8;
            int edge=ridge+8+((u*3+(u>>1)*7)%9)+(u>46&&u<70?8:0);
            for(int v=0;v<sz;++v){
                int b=v<sz/2?v:sz-1-v;
                if(d<20&&b<20&&(20-d)*(20-d)+(20-b)*(20-b)>400)continue;
                Pixel c=over(rgb(0x254572),rgb(0xff9b72),v<80?v*2/5:32);
                int a=u-87,h=v-38;
                if(a*a+h*h<400)c=rgb(0xffda97);
                if(v>=ridge){
                    bool sunlit=u>64-(v-39)*2/5;
                    c=sunlit?rgb(0xac5662):rgb(0x353f67);
                    if(v<edge)c=sunlit?rgb(0xffb080):rgb(0xc0d9f2);
                    if(v>48 && u+v>118 && u+v<129)c=rgb(0x724362);
                    if(v>98-u/4+__builtin_abs(29-u%61)/3)c=rgb(0x243255);
                    if(v>88+u/5+__builtin_abs(11-u%25)/4)c=rgb(0x102643);
                }
                at(i,89+v)=c;
            }
        }
        dot(56,111,1,fg);dot(78,126,1,fg);dot(66,138,1,muted);
    }
    void title(){
        char line[2][132]{};
        int row=0,w=0,n=0;
        auto p=reinterpret_cast<const unsigned char*>(track.title);
        bool unknown=false;
        while(*p){
            auto first=p;
            unsigned cp=*p++;
            if(cp>=224 && cp<240 && (p[0]&192)==128 && (p[1]&192)==128){
                cp=((cp&15)<<12)|((p[0]&63)<<6)|(p[1]&63);p+=2;
            }else if(cp>=194 && cp<224 && (*p&192)==128){
                cp=((cp&31)<<6)|(*p++&63);
            }else if(cp>=128){unknown=true;break;}
            auto g=find(28*65536u+cp,false);
            if(!g){unknown=true;break;}
            if(w+g->adv>(row?238:267)){
                if(row){std::strcpy(line[1]+n,"…");break;}
                ++row;w=n=0;
            }
            if(w==0 && cp==' ')continue;
            while(first<p)line[row][n++]=char(*first++);
            w+=g->adv;
        }
        if(unknown || !line[0][0]){
            std::snprintf(line[0],sizeof line[0],"曲目 %02d",track.index+1);
            row=0;
        }
        text(line[0],28,182,row?147:162,fg);
        if(row)text(line[1],28,182,183,fg);
    }
    void seekIcon(int x,int sign,Pixel color){
        for(int j=-12;j<=12;++j){
            int len=18-__builtin_abs(j)*17/12;
            box(sign>0?x-11:x+11-len,playY+j,len,1,0,color);
        }
        box(x+(sign>0?9:-14),playY-13,5,27,2,color);
    }
    void musicPanel(){
        const State s=track.state;
        bool playing=s==State::Playing,available=playable(s)&&track.count>0;
        text("音乐",31,36,46,fg);
        closeButton();
        const char* label=playing?"播放中":s==State::Paused?"已暂停":available?"待播放":"TF 卡";
        box(120,27,108,38,19,card);
        dot(140,46,4,playing?mint:accent);
        text(label,20,153,46,playing?mint:muted);
        cover();
        if(available){
            char info[64];
            // Only render supported ASCII format labels supplied by the codec.
            bool format=track.format[0]!=0;
            for(const char* t=track.format;*t;++t)if(*t<32 || *t>126)format=false;
            std::snprintf(info,sizeof info,"%02d / %02d   %s",track.index+1,track.count,
                          format?track.format:"");
            text(info,20,182,109,blue);
            title();
        }else{
            const char* hint=s==State::NoCard?"请插入 TF 卡":s==State::Empty?"未找到歌曲":
                             s==State::Error?"读取失败":"正在扫描…";
            if(s==State::Error&&!std::strcmp(track.format,"AV3A")){
                text("AV3A 全景声",28,182,128,fg);
                text("请换用 MP3",28,182,174,blue);
            }else text(hint,28,182,148,fg);
        }
        int elapsed=track.elapsed<0?0:track.elapsed,length=track.duration;
        if(!available)elapsed=length=0;
        if(length>0 && elapsed>length)elapsed=length;
        int pos=length>0?int(400LL*elapsed/length):0;
        box(37,238,406,6,3,rail);
        if(available){
            box(37,238,pos+6,6,3,accent);
            dot(40+pos,241,6,accent);
        }
        char t[24];
        std::snprintf(t,sizeof t,"%02d:%02d",elapsed/60,elapsed%60);
        text(t,20,36,267,muted);
        if(length>0)std::snprintf(t,sizeof t,"%02d:%02d",length/60,length%60);
        else std::strcpy(t,"--:--");
        text(t,20,444-text(t,20,0,0,muted,false),267,muted);
        if(available){
            seekIcon(prevX,-1,track.count>1?fg:rail);
            seekIcon(nextX,1,track.count>1?fg:rail);
            dot(240,playY,45,rgb(0x322d2c));
            dot(240,playY,41,accent);
            if(playing){
                box(227,playY-16,9,32,3,ink);box(244,playY-16,9,32,3,ink);
            }else{
                for(int j=-16;j<=16;++j)box(231,playY+j,27-(26*__builtin_abs(j))/16,1,0,ink);
            }
        }else if(retry(s)){
            box(151,302,178,58,29,blue);
            center("重新扫描",22,240,playY,ink);
        }
        const int vol=track.volume<0?0:(track.volume>100?100:track.volume);
        text("音量",20,31,volumeY,muted);
        const int knob=volumeLeft+(volumeRight-volumeLeft)*vol/100;
        box(volumeLeft-4,volumeY-4,volumeRight-volumeLeft+8,8,4,rail);
        box(volumeLeft-4,volumeY-4,knob-volumeLeft+8,8,4,blue);
        dot(knob,volumeY,12,fg);
        std::snprintf(t,sizeof t,"%d%%",vol);
        text(t,20,448-text(t,20,0,0,fg,false),volumeY,fg);
    }
    // The small RGB565 palettes and index maps stay in flash. Each
    // renderer touches only its own strip and shares no scratch buffers.
    void portrait(int x,int y,bool thumb,int n,bool unavailable=false){
        constexpr int dayWidth=106,dayHeight=177;
        constexpr int thumbWidth=120,thumbHeight=88;
        static_assert(sizeof(galleryThumbs)==Rows*thumbWidth*thumbHeight);
        static_assert(sizeof(galleryPhotos)==8*dayWidth*dayHeight);
        int w=thumb?thumbWidth:dayWidth,h=thumb?thumbHeight:dayHeight;
        if(x>=left+width||x+w<=left)return;
        int a=left>x?left-x:0,b=left+width<x+w?left+width-x:w;
        // The demo strip illustrates a lighting cycle. Both Gongga angles
        // share a strip. The shader and mountain data come from the renderer.
        const int i=n+(!thumb && galleryView.meili?4:0);
        const Pixel* pal=galleryColors+256*(thumb?i:Rows+i);
        const auto* image=(thumb?galleryThumbs:galleryPhotos)+i*w*h;
        int r=thumb?16:22;
        for(int v=0;v<h;++v){
            int bottom=v<h/2?v:h-1-v;
            int dy=bottom<r?2*(r-bottom)-1:0;
            int dim=unavailable?17:!thumb&&v>100?(v-100)*27/76:0;
            for(int u=a;u<b;++u){
                int ix=thumb?u:n*w+u;
                int ww=thumb?w:dayWidth*4;
                int edge=ix<ww/2?ix:ww-1-ix;
                int dx=edge<r?2*(r-edge)-1:0;
                Pixel color=pal[image[v*w+u]];
                if(dim)color=over(color,bg,dim);
                Pixel& p=at(x+u,y+v);
                if(!dy||!dx){p=color;continue;}
                int q=(2*r+1)*(2*r+1)-dx*dx-dy*dy;
                if(q>0)p=q>=8*r?color:over(p,color,4*q/r);
            }
        }
    }
    void swipeHint(bool leftward){
        const int sign=leftward?-1:1,x=leftward?193:287;
        center(leftward?"左滑返回":"右滑返回",20,240-18*sign,439,muted2);
        box(x-13,438,27,3,1,muted2);
        for(int t=0;t<9;++t)for(int dy:{-1,1})dot(x+sign*(13-t),439+dy*t,2,muted2);
    }
    void demoPanel(){
        text("光照演示",31,36,46,fg);
        text(galleryView.meili?"梅里雪山":"贡嘎雪山",20,178,49,muted);
        closeButton();
        constexpr const char* times[]={"日出","正午","日落","星夜"};
        for(int n=0;n<4;++n){
            int x=28+n*106;
            portrait(x,86,false,n);
            center(times[n],20,x+53,235,fg);
        }
        for(int i=1;i<4;i++)box(27+i*106,86,2,177,0,bg);
        box(28,switchTop,424,switchHeight,24,card);
        text("演示模式",28,51,318,fg);
        text("30 秒看一天，循环播放",20,52,364,muted);
        bool on=galleryView.demo;
        box(345,315,84,48,24,on?accent:rail);
        dot(on?405:369,339,19,on?ink:fg);
        swipeHint(true);
    }
    void checkmark(int x,int y,bool selected,bool disabled){
        if(disabled)return;
        dot(x,y,18,selected?accent:rail);
        if(!selected){dot(x,y,15,card);return;}
        for(int i=0;i<7;++i)dot(x-9+i,y-1+i,2,ink);
        for(int i=0;i<=12;++i)dot(x-3+i,y+5-i,2,ink);
    }
    void storageMark(int x,int y,bool sd,Pixel c,Pixel base){
        if(sd){
            box(x,y-10,17,20,3,c);
            box(x+2,y-8,13,16,2,base);
            for(int i=0;i<6;i++)box(x+11+i,y-10,6-i,i+1,0,base);
            for(int k=0;k<3;k++)box(x+3+k*3,y-6,2,6,0,c);
            for(int i=0;i<6;i++)box(x+10+i,y-10+i,2,2,0,c);
        }else{
            box(x,y-9,18,18,4,c);
            box(x+2,y-7,14,14,2,base);
            box(x+5,y-4,8,8,2,c);
            for(int i=0;i<3;++i){
                box(x+4+i*4,y-11,2,3,1,c);box(x+4+i*4,y+8,2,3,1,c);
                box(x-2,y-5+i*4,3,2,1,c);box(x+17,y-5+i*4,3,2,1,c);
            }
        }
    }
    void mountainRow(int row){
        const int y=cardTop+row*cardStep;
        const bool far=row==Wide;
        const bool selected=row==(galleryView.meili?Meili:galleryView.far?Wide:NearPeak);
        const auto storage=rowStorage(row,galleryView);
        const bool disabled=storage!=gallery::Card::Ready;
        Pixel base=selected?rgb(0x26272b):card;
        box(28,y,424,cardHeight,24,selected?accent:base);
        if(selected)box(30,y+2,420,cardHeight-4,22,base);
        portrait(37,y+8,true,row,disabled);
        text(row==Meili?"梅里雪山":far?"贡嘎远景":"贡嘎近景",28,174,y+34,disabled?muted:fg);
        Pixel label=selected?accent:muted;
        const char* subtitle=row==Meili?"TF 卡 · 明永冰川":far?"TF 卡":"内置";
        if(disabled){
            if(storage==gallery::Card::Checking)subtitle="TF 卡 · 正在读取…";
            else if(storage==gallery::Card::Missing)subtitle=far?"TF 卡 · 未找到远景":"TF 卡 · 未找到梅里";
            else subtitle="TF 卡 · 读取失败";
        }
        storageMark(176,y+73,row!=NearPeak,label,base);
        text(subtitle,18,204,y+73,label);
        checkmark(414,y+52,selected,disabled);
    }
    void mountainPanel(){
        text("选择雪山",31,36,46,fg);
        closeButton();
        for(int i=0;i<Rows;i++)mountainRow(i);
        swipeHint(false);
    }
    void network(){
        // Network arcs drawn procedurally in panel space.
        for(int i=-17;i<=17;++i){
            dot(50+i,233+(i*i)/44,2,blue);
            if(i>=-11&&i<=11)dot(50+i,242+(i*i)/29,2,blue);
        }
        dot(50,253,4,blue);
        text("Wi-Fi",26,78,243,fg);
        box(285,217,165,52,26,status.active?rail:blue);
        center(status.active?"结束配网":"开始配网",22,368,243,status.active?fg:ink);
        dot(42,289,5,status.connected?mint:muted2);
        text(status.connected?"已连接":"未连接",20,58,289,status.connected?mint:muted);
        dot(206,289,5,status.synced?mint:muted2);
        text(status.synced?"已自动校时":"等待校时",20,222,289,status.synced?mint:muted);
        box(28,315,424,138,24,card);
        if(status.active){
            char clock[16];
            int sec=status.seconds;
            if(sec<0)sec=0;
            std::snprintf(clock,sizeof clock,"%02d:%02d",sec/60,sec%60);
            text("热点",20,48,343,muted);
            text(status.ap,22,136,343,fg);
            text(clock,20,366,343,blue);
            text("密码",20,48,383,muted);
            text(status.code,31,136,383,accent);
            text("浏览器",20,48,424,muted);
            text("http://192.168.4.1",22,136,424,blue);
        }else{
            dot(63,360,16,rail);center("1",20,63,360,fg);
            text("手机连接画框热点",20,98,360,fg);
            dot(63,407,16,rail);center("2",20,63,407,fg);
            text("选择 2.4 GHz Wi-Fi",20,98,407,fg);
        }
    }
};
}
void paint(snow::Pixel* p,int x,int width){
    if(!p||x<0||x>=480||width<1||width>480-x)return;
    Canvas c{p,x,width};
    if(!visible()){c.gear();return;}
    for(int i=0;i<480*width;++i)p[i]=bg;
    if(view&Player){c.musicPanel();return;}
    if(view&DemoPage){c.demoPanel();return;}
    if(view&Mountains){c.mountainPanel();return;}
    c.heading();c.lighting();c.network();
}
}
