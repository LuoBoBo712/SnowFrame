#include "settings.h"
#include "contact.h"
#include "menu_drag.h"
#include "music.h"
#include "gallery.h"
#include "scenecard.h"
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
std::atomic<bool> enabled{false},movingPage{false},contactDown{false};
// Low 14 bits retain the committed view. Publish the drag in the same
// word so the other core cannot see a new intent paired with an old offset.
constexpr unsigned dragShift=14,shownShift=17,baseMask=(1u<<dragShift)-1;
static_assert((Pages|Toggle|Stored)<=baseMask);
Page pageOf(unsigned flags){
    if(flags&Player)return Page::Music;
    if(flags&Menu)return Page::Settings;
    if(flags&DemoPage)return Page::Demo;
    if(flags&Mountains)return Page::Mountains;
    return Page::None;
}
unsigned flagOf(Page p){
    return p==Page::Music?Player:p==Page::Settings?Menu:p==Page::Demo?DemoPage:p==Page::Mountains?Mountains:0;
}
Drag unpack(unsigned state){return {Page((state>>dragShift)&7u),int(state>>shownShift)};}
Drag latched{};
unsigned emptyPackets=0;
bool ignoreContact=false;
board::Contact finger;
Action event=Action::None;
bool clockOpen=false,firstTap=false,toggled=false;
unsigned lastTap=0,lastToggle=0;
constexpr int playY=331,prevX=111,nextX=369,volumeY=423,volumeLeft=93,volumeRight=355;
constexpr int seekLeft=40,seekSpan=400,seekY=241;
using State=music::State;
using Cmd=music::Command;
// Single producer on the sensor task. Only the main renderer speaks to the
// player. Hiding the panel cancels pending taps without changing playback.
// The high word identifies the controls shown at touch-down. The low
// word holds a state + seek capability, or a request and slider value.
enum Request:unsigned {Idle,Start,Pause,Prev,Next,Refresh,Close,OpenList,Back,ModeStep,
                       PagePrev,PageNext,Pick=16,Volume=100,Seek=256};
constexpr unsigned CanSeek=256,ListOpen=512,CanList=1024,tokenMask=0xffff0000u;
constexpr int listTop=82,listStep=62,listHeight=57,perPage=5;
static_assert(Pick+perPage<Volume);
std::atomic<unsigned> key{Idle},displayToken{0},scrub{0};
std::atomic<bool> closePending{false};
music::Status track{};
unsigned generation=0;
bool armed=false,confirmed=false;
bool sliding=false;
unsigned candidate=Idle,pressedToken=0;
int previousLevel=-1;
// Renderer-only snapshot. Never read the moving finger from a strip worker.
// The list is a snapshot of the visible five rows. The other core only
// paints this snapshot; neither paint nor touch reads the TF catalogue.
int listFirst=-1;
music::Entry rows[perPage];
int preview=-1;
int64_t previewUntil=0;
unsigned awaitingSerial=0;
bool playable(State s){return s==State::Ready||s==State::Playing||s==State::Paused;}
bool retry(State s){return s==State::NoCard||s==State::Empty||s==State::Error;}
bool inside(int x,int y,int cx,int r){
    const int dx=x-cx,dy=y-playY;
    return dx*dx+dy*dy<=r*r;
}
unsigned hit(int x,int y,unsigned token){
    const auto s=State(token&255);
    if(x>=371 && y<77)return Close;
    if(token&ListOpen){
        if(x<102 && y<77)return Back;
        if(y>=395 && y<=461)return x<167?PagePrev:x>312?PageNext:Idle;
        if(x>=25 && x<455 && y>=listTop && y<listTop+listStep*perPage &&
           (y-listTop)%listStep<listHeight)return Pick+(y-listTop)/listStep;
        return Idle;
    }
    if((token&CanList) && x>=235 && x<=363 && y<77)return OpenList;
    if(playable(s) && (token&CanList) && x>=303 && x<=458 && y>=79 && y<=135)return ModeStep;
    if(y>=volumeY-28 && y<=volumeY+28 && x>=volumeLeft-14 && x<=volumeRight+14)return Volume;
    if(retry(s) && x>=151 && x<=329 && y>=302 && y<=360)return Refresh;
    if(!playable(s))return Idle;
    if((token&CanSeek) && y>=seekY-23 && y<=seekY+23 &&
       x>=seekLeft-16 && x<=seekLeft+seekSpan+16)return Seek;
    if(inside(x,y,240,39))return s==State::Playing?Pause:Start;
    if(inside(x,y,prevX,37))return Prev;
    if(inside(x,y,nextX,37))return Next;
    return Idle;
}
void closePlayer(){
    candidate=Idle;
    scrub.store(0);
    key.store(Idle);
    displayToken.store(0);
    intent.fetch_and(baseMask&~Player);
    closePending.store(true);
    armed=false;
}
// Wait for direction or a confirmed tap before changing a slider. A
// horizontal drag owns the contact until release, even off the track.
bool sliderTrack(int x,int y){
    int dx=__builtin_abs(x-finger.x0),dy=__builtin_abs(y-finger.y0);
    if(dx>=12 && dx>=2*dy)sliding=true;
    return sliding;
}
void adjustVolume(int x){
    int pos=x<volumeLeft?volumeLeft:(x>volumeRight?volumeRight:x);
    constexpr int span=volumeRight-volumeLeft;
    int level=((pos-volumeLeft)*100+span/2)/span;
    if(level!=previousLevel)key.store(Volume+level);
    previousLevel=level;
}
void previewSeek(int x){
    int dx=x-seekLeft;
    if(dx<0)dx=0;
    if(dx>seekSpan)dx=seekSpan;
    const unsigned value=(dx*1000+seekSpan/2)/seekSpan;
    scrub.store((pressedToken&tokenMask)|(Seek+value));
}
void musicTouch(unsigned now,bool valid,bool active,bool multiple,int x,int y,
                bool wasDown,board::Contact::Result gesture){
    if(!armed){
        // A continuing swipe or a brief missing packet can never press a key.
        if(!finger.down && now-finger.seen>=240 && displayToken.load())armed=true;
        return;
    }
    if((valid && multiple) || finger.blocked){candidate=Idle;scrub.store(0);return;}
    if(valid && active && !finger.blocked){
        if(!wasDown){
            pressedToken=displayToken.load();
            candidate=hit(x,y,pressedToken);
            confirmed=false;
            previousLevel=-1;
        }
        if(candidate==Volume){
            if(sliderTrack(x,y))adjustVolume(x);
        }else if(candidate==Seek){
            const bool drag=sliderTrack(x,y);
            if(displayToken.load()!=pressedToken || (!drag && __builtin_abs(y-finger.y0)>16)){
                candidate=Idle;scrub.store(0);
                return;
            }
            previewSeek(x);
            if(wasDown)confirmed=true;
        }else{
            int dx=x-finger.x0,dy=y-finger.y0;
            if(dx*dx+dy*dy>14*14 || hit(x,y,pressedToken)!=candidate)candidate=Idle;
            if(!wasDown)return;
            confirmed=true;
        }
    }
    if(valid && !active && wasDown)confirmed=true;
    if(finger.down)return;
    const unsigned action=candidate;
    candidate=Idle;
    if(action==Seek){
        // Contact::Tap excludes drags. Commit once after release settles.
        const auto target=scrub.load();
        if(confirmed && (sliding || gesture==board::Contact::Tap) &&
           target && pressedToken==displayToken.load())key.store(target);
        scrub.store(0);
        return;
    }
    if(gesture!=board::Contact::Tap || action==Idle)return;
    if(action==Volume){
        if(!sliding)adjustVolume(finger.x0);
        return;
    }
    if(action==Close){
        closePlayer();
        return;
    }
    if(!pressedToken || displayToken.load()!=pressedToken)return;
    // A lone, unconfirmed point followed by silence is insufficient to start.
    if(!confirmed && (action==Start || action==ModeStep || action>=Pick))return;
    key.store((pressedToken&tokenMask)|action);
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
bool directed(unsigned now,bool valid,bool active,bool multi,int along,int across){
    if(!valid || !active || multi || finger.blocked || now-finger.start>=1200)return false;
    return along>=72 && along>=2*__builtin_abs(across);
}
// Three public scenes. Show an optional fourth row only for an installed extension.
enum MountainRow {Meili,NearPeak,Wide,Namcha,Rows};
gallery::Card rowStorage(int row,const gallery::Status& s){
    return row==Namcha?s.namchaCard:row==Meili?s.meiliCard:row==Wide?s.card:s.closeCard;
}
constexpr int cardHeight=78;
struct Picker {
    int top,step,count;
    explicit Picker(const gallery::Status& s){
        const bool extra=s.namcha || s.namchaCard==gallery::Card::Ready || s.namchaCard==gallery::Card::Error;
        top=extra?80:96;step=extra?84:96;count=extra?Rows:Namcha;
    }
};
constexpr int switchTop=280, switchHeight=118;
// A rescan can add/remove a row while the finger is down. Do not
// interpret the release as a tap on a different card.
int pressedRows=0;
void sideTouch(unsigned flags,board::Contact::Result g){
    const bool lighting=flags&DemoPage;
    if(g!=board::Contact::Tap)return;
    const int x=finger.x0,y=finger.y0;
    if(!(x>=371 && y<77)){
        if(x<28 || x>=452)return;
        auto s=gallery::status();
        if(lighting){
            if(y<switchTop || y>=switchTop+switchHeight)return;
            gallery::setDemo(!s.demo);
        }else{
            const Picker layout(s);
            if(pressedRows!=layout.count || y<layout.top)return;
            int row=(y-layout.top)/layout.step;
            if(row>=layout.count || (y-layout.top)%layout.step>=cardHeight)return;
            if(rowStorage(row,s)!=gallery::Card::Ready)return;
            // A tap on Meili also cancels any pending return from a TF rescan.
            if(row==Namcha)gallery::selectNamcha();
            else if(row==Meili)gallery::selectMeili();
            else gallery::select(row==Wide);
        }
    }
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
bool hasList(){
    return track.count>0 && track.state!=State::Scanning && track.state!=State::Empty &&
           track.state!=State::NoCard;
}
void playerControls(){
    generation=(generation%65535)+1;
    const bool seekable=playable(track.state) && track.count>0 && track.duration>0;
    displayToken.store((generation<<16)|unsigned(track.state)|(seekable?CanSeek:0u)|
                       (hasList()?CanList:0u)|(listFirst>=0?ListOpen:0u));
    previewUntil=0;
}
void showPage(int first){
    if(first==listFirst)return;
    listFirst=-1;
    if(first>=0 && first<track.count && hasList()){
        listFirst=first;
        for(int i=0;i<perPage && first+i<track.count;++i){
            auto& r=rows[i];
            if(!music::entry(first+i,track.revision,r)){listFirst=-1;break;}
            r.title[sizeof r.title-1]=r.format[sizeof r.format-1]=0;
        }
    }
    ++rev;
    playerControls();
}
void updatePlayer(unsigned next){
    if(!(next&Player))return;
    // A hide and reopen can happen between frames. Always refresh the
    // controls from live playback before accepting a new tap.
    const bool entering=closePending.exchange(false) || !(view&Player);
    auto s=music::status();
    s.title[sizeof s.title-1]=s.format[sizeof s.format-1]=0;
    const bool reset=entering || track.revision!=s.revision || track.count!=s.count;
    if(reset)listFirst=-1;
    const bool changed=reset || track.state!=s.state || track.index!=s.index || track.mode!=s.mode ||
        track.duration!=s.duration ||
        std::strcmp(track.title,s.title) || std::strcmp(track.format,s.format);
    if(changed || track.volume!=s.volume || track.elapsed!=s.elapsed){
        track=s;
        if(changed || listFirst<0)++rev;
    }
    if(changed)playerControls();
    // Read before consuming key. On release the sensor stores the final
    // request before clearing scrub, so no frame falls back to stale time.
    const unsigned drag=scrub.load();
    const unsigned pendingKey=key.exchange(Idle);
    if(!(intent.load()&Player))return;
    const unsigned op=pendingKey&65535;
    const bool current=(pendingKey>>16)==generation;
    int pos=-1;
    if(current && op>=Seek && op<=Seek+1000){
        pos=int(op-Seek);
        awaitingSerial=s.seekSerial;
        previewUntil=esp_timer_get_time()+900000;
        music::post(Cmd::Seek,pos);
    }else if((drag>>16)==generation){
        pos=int((drag&65535)-Seek);
        previewUntil=0;
    }else if(previewUntil && s.seekSerial==awaitingSerial && esp_timer_get_time()<previewUntil){
        pos=preview;
    }else previewUntil=0;
    if(pos!=preview){preview=pos;++rev;}
    if(entering){
        if(s.state==State::Empty||s.state==State::NoCard)music::post(Cmd::Rescan);
        return;
    }
    if(!pendingKey || op>=Seek)return;
    if(listFirst>=0){
        if(!current)return;
        if(op==Back)showPage(-1);
        if(op==PagePrev && listFirst>=perPage)showPage(listFirst-perPage);
        if(op==PageNext && listFirst+perPage<s.count)showPage(listFirst+perPage);
        if(op>=Pick && op<Pick+perPage && hasList()){
            const int index=listFirst+int(op-Pick);
            if(index<s.count){
                music::select(index,s.revision);
                showPage(-1);
            }
        }
        return;
    }
    if(op>=Volume){music::post(Cmd::Volume,int(op-Volume));return;}
    if(!current)return;
    if(op==OpenList && hasList()){showPage(s.index/perPage*perPage);return;}
    if(op==Refresh && retry(s.state))music::post(Cmd::Rescan);
    if(!playable(s.state) || s.count<=0)return;
    if(op==ModeStep)music::post(Cmd::SetMode,(int(s.mode)+1)%4);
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
    latched={};emptyPackets=0;
    lastSaved=view=value;
    pending=false;saveError=!storage;
    intent.store(value);
    enabled.store(true);
}
void cancelTouch(){
    intent.fetch_and(baseMask);emptyPackets=0;
    finger={};contactDown.store(false);event=Action::None;firstTap=false;ignoreContact=false;
    sliding=false;
    candidate=Idle;armed=confirmed=false;pressedToken=0;
    scrub.store(0);key.store(Idle);
}
bool touching(){return finger.down;}
bool canPreview(){return !movingPage.load() && !contactDown.load() && !(intent.load()&Pages);}
bool poll(unsigned now){
    if(finger.down && (intent.load()>>dragShift))return now-finger.lastPoll>=20;
    return finger.poll(now);
}
void clockShown(bool shown){clockOpen=shown;}
Action action(){return event;}
void sample(unsigned now,bool valid,bool active,bool multi,int x,int y){
    event=Action::None;
    if(!enabled.load())return;
    const unsigned published=intent.load();
    unsigned flags=published&baseMask;
    auto follow=unpack(published);
    const bool wasDown=finger.down;
    const bool captured=follow.page!=Page::None;
    if(!captured || (valid && (active || multi)))emptyPackets=0;
    else if(valid && emptyPackets<2)++emptyPackets;
    // Only a captured drag can use the fast release path. A single empty
    // packet or silence cannot synthesize a button press or a new gesture.
    const auto g=finger.step(now,valid,active,multi,x,y,captured && emptyPackets>=2);
    if(finger.down!=wasDown)contactDown.store(finger.down);
    if(!wasDown)sliding=false;
    const int dx=x-finger.x0,dy=y-finger.y0;
    const bool point=valid && active && !multi && !finger.blocked;
    const Page current=pageOf(flags);
    // A finger that acquired the page keeps ownership through all of its
    // frames. A second finger aborts the drag, never invoking a control.
    if(captured && ((valid && multi) || finger.blocked)){
        intent.store(flags);
        ignoreContact=finger.down;
        return;
    }
    if(!captured && (movingPage.load() || ignoreContact)){
        ignoreContact=finger.down;
        candidate=Idle;sliding=false;firstTap=false;
        scrub.store(0);
        return;
    }
    if(!captured && point && wasDown && !sliding && now-finger.start<1200){
        follow.page=gesture::begin(current,finger.y0,dx,dy);
        if(follow.page!=Page::None){
            finger.moved=true;
            firstTap=false;candidate=Idle;confirmed=false;
            scrub.store(0);
        }
    }
    if(follow.page!=Page::None){
        const bool closing=current!=Page::None;
        if(finger.down){
            if(point){
                follow.shown=gesture::position(follow.page,closing,dx,dy);
                intent.store(flags|(unsigned(follow.page)<<dragShift)|(unsigned(follow.shown)<<shownShift));
            }
            return;
        }
        if(gesture::commit(follow.page,closing,follow.shown,finger.x0,finger.y0)){
            if(closing){
                if(flags&Player){closePlayer();return;}
                flags&=~Pages;
            }else{
                flags|=flagOf(follow.page);
                if(flags&Player)armed=false;
                event=Action::Open;
            }
        }
        intent.store(flags);
        return;
    }
    if(flags&Player){
        if(armed && wasDown && (pressedToken&ListOpen) && pressedToken==displayToken.load() &&
           directed(now,valid,active,multi,__builtin_abs(dx),dy)){
            candidate=Idle;finger.blocked=true;
            key.store((pressedToken&tokenMask)|(dx<0?PageNext:PagePrev));
            return;
        }
        musicTouch(now,valid,active,multi,x,y,wasDown,g);
        return;
    }
    const int x0=finger.x0,y0=finger.y0;
    if(firstTap && now-lastTap>535)firstTap=false;
    if(flags&Sides){
        if(!wasDown && point && (flags&Mountains))pressedRows=Picker(gallery::status()).count;
        sideTouch(flags,g);
        return;
    }
    if(!(flags&Menu)){
        if(g==board::Contact::Center){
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
    if(y0>=sliderY-29 && y0<=sliderY+31){
        if(g==board::Contact::Tap&&!sliding)x=x0;
        else if(!valid||!active||multi||finger.blocked||!sliderTrack(x,y))return;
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
    const unsigned published=intent.load();
    const unsigned next=published&baseMask;
    latched=unpack(published);
    // Preview real data, without publishing controls, rescanning TF, or
    // selecting a song until release confirms the menu.
    if(latched.page==Page::Music && !(next&Player)){
        track=music::status();
        track.title[sizeof track.title-1]=track.format[sizeof track.format-1]=0;
        listFirst=preview=-1;
    }
    updatePlayer(next);
    if((next&Sides) || latched.page==Page::Demo || latched.page==Page::Mountains){
        auto s=gallery::status();
        if((next&Mountains) && !(view&Mountains)){
            auto retryPack=[](gallery::Card c){
                return c==gallery::Card::Missing || c==gallery::Card::Error;
            };
            if(retryPack(s.closeCard)||retryPack(s.card)||retryPack(s.namchaCard)){
                gallery::probe();
                if(music::status().state==State::NoCard)music::post(Cmd::Rescan);
            }
        }
        if(s.demo!=galleryView.demo||s.far!=galleryView.far||s.meili!=galleryView.meili||
           s.card!=galleryView.card||s.meiliCard!=galleryView.meiliCard||s.closeCard!=galleryView.closeCard||
           s.namcha!=galleryView.namcha||s.namchaCard!=galleryView.namchaCard){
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
    if((view&Menu) || latched.page==Page::Settings){
        auto s=provision::status();
        if(!same(status,s)){status=s;++rev;}
    }else if(status.active){
        status={};
    }
}
bool visible(){return (view&Pages)!=0;}
Page page(){return pageOf(view);}
Drag drag(){return latched;}
void blockActions(bool moving){movingPage.store(moving);}
unsigned revision(){return rev;}
int brightness(int automatic){
    if(view&Auto){
        const int val=automatic<13?13:(automatic>255?255:automatic);
        unsigned pct=(val*100+127)/255;
        if(pct!=autoPct){autoPct=pct;if(view&Menu)++rev;}
        return val;
    }
    return int((view&255)*255+50)/100;
}

namespace {
using snow::Pixel;
struct Letter {unsigned key,offset; unsigned char w,h; signed char x,y; unsigned char adv;};
#include "settings_font.inc"
#include "gallery_assets.inc"
#include "namcha_glyphs.inc"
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
        for(const auto& g:namchaGlyphs)if(g.key==key){*data=namchaMasks;return &g;}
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
    int originY=0;
    Pixel& at(int x,int y){return buf[(y-originY)*width+x-left];}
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
    // Composite the whole gear once. Its centre and teeth overlap;
    // fading the individual drawing operations would darken those pixels.
    void __attribute__((noinline)) fadedGear(int opacity){
        constexpr int rows=56, top=25, chunk=8;
        Pixel work[chunk*rows];
        const int alpha=(opacity*32+127)/255;
        const int end=left+width<449?left+width:449;
        for(int x=left<393?393:left;x<end;x+=chunk){
            const int n=end-x<chunk?end-x:chunk;
            Canvas layer{work,x,n,top};
            for(int y=top;y<top+rows;++y)
                for(int k=x;k<x+n;++k)layer.at(k,y)=at(k,y);
            layer.gear();
            for(int y=top;y<top+rows;++y)
                for(int k=x;k<x+n;++k)at(k,y)=over(at(k,y),layer.at(k,y),alpha);
        }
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
    // Decode at most 127 source bytes. A missing glyph replaces just that
    // codepoint, preserving useful text before and after it.
    void title(const char* name,int number,int y,Pixel color,bool single=false){
        char line[2][132]{};
        int row=0,w=0,n=0;
        auto p=reinterpret_cast<const unsigned char*>(name);
        while(*p){
            auto first=p;
            unsigned cp=*p++;
            if(cp>=224 && cp<240 && (p[0]&192)==128 && (p[1]&192)==128){
                cp=((cp&15)<<12)|((p[0]&63)<<6)|(p[1]&63);p+=2;
            }else if(cp>=194 && cp<224 && (*p&192)==128){
                cp=((cp&31)<<6)|(*p++&63);
            }else if(cp>=128){
                while((*p&192)==128)++p;
                cp=0;
            }
            auto g=find(28*65536u+cp,false);
            const bool unknown=!g;
            if(!g)g=find(28*65536u+'?');
            if(!g)break;
            if(w+g->adv>(single?(*p?238:266):row?238:267)){
                if(single || row){std::strcpy(line[row]+n,"…");break;}
                ++row;w=n=0;
            }
            if(w==0 && cp==' ')continue;
            if(unknown)line[row][n++]='?';
            else while(first<p)line[row][n++]=char(*first++);
            w+=g->adv;
        }
        if(!line[0][0])std::snprintf(line[0],sizeof line[0],"曲目 %02d",number);
        text(line[0],28,single?87:182,row?y-15:y,color);
        if(row)text(line[1],28,182,y+21,color);
    }
    void chevron(int x,int y,int sign,Pixel color){
        for(int t=-8;t<=8;++t)dot(x+sign*(4-__builtin_abs(t)),y+t,2,color);
    }
    void playlist(){
        dot(58,46,26,card);
        chevron(57,46,-1,blue);
        text("播放列表",28,100,46,fg);
        char label[28];
        std::snprintf(label,sizeof label,"%d 首",track.count);
        text(label,20,364-text(label,20,0,0,muted,false),46,muted);
        closeButton();
        for(int i=0;i<perPage && listFirst+i<track.count;++i){
            int index=listFirst+i,top=listTop+i*listStep,y=top+listHeight/2;
            bool current=index==track.index;
            const auto& r=rows[i];
            box(27,top,426,listHeight,14,current?rgb(0x332d29):card);
            if(current)box(27,y-13,4,26,2,accent);
            std::snprintf(label,sizeof label,"%02d",index+1);
            center(label,20,57,y,current?accent:muted2);
            title(r.title,index+1,y,current?accent:fg,true);
            // The worker returns a short codec label, never a file path.
            center(r.format,20,402,y,current?accent:muted);
        }
        bool prev=listFirst>0,next=listFirst+perPage<track.count;
        box(35,403,123,47,21,card);
        box(322,403,123,47,21,card);
        chevron(58,426,-1,prev?blue:rail);
        center("上一页",20,111,426,prev?blue:muted2);
        center("下一页",20,369,426,next?blue:muted2);
        chevron(422,426,1,next?blue:rail);
        std::snprintf(label,sizeof label,"%d / %d",listFirst/perPage+1,(track.count+perPage-1)/perPage);
        center(label,20,240,426,fg);
    }
    void listButton(){
        const Pixel color=hasList()?blue:muted2;
        box(248,24,112,44,22,card);
        for(int i=-1;i<=1;i++){
            dot(267,46+i*7,2,color);
            box(273,44+i*7,16,3,1,color);
        }
        center("列表",20,323,46,color);
    }
    void modeButton(){
        using Mode=music::Mode;
        const auto mode=track.mode;
        const Pixel color=mode==Mode::Once?blue:accent;
        const char* label=mode==Mode::RepeatOne?"单曲循环":mode==Mode::RepeatAll?"列表循环":
                          mode==Mode::Shuffle?"随机播放":"播完停止";
        box(312,88,138,42,21,mode==Mode::Once?card:rgb(0x332d29));
        if(mode==Mode::Once)box(330,103,12,12,3,color);
        else for(int sign:{-1,1}){
            const int y=109+sign*6;
            const int dir=mode==Mode::Shuffle?1:-sign;
            const int endx=336+dir*9;
            for(int j=-9;j<=9;++j)
                box(336+j,(mode==Mode::Shuffle?109+sign*j*2/3:y)-1,2,3,1,color);
            for(int k=0;k<5;++k)for(int v:{-1,1})
                box(endx-dir*k,y+v*k-1,2,3,1,color);
        }
        center(label,20,395,109,color);
    }
    void seekIcon(int x,int sign,Pixel color){
        for(int j=-12;j<=12;++j){
            int len=18-__builtin_abs(j)*17/12;
            box(sign>0?x-11:x+11-len,playY+j,len,1,0,color);
        }
        box(x+(sign>0?9:-14),playY-13,5,27,2,color);
    }
    void musicPanel(){
        if(listFirst>=0){playlist();return;}
        const State s=track.state;
        bool playing=s==State::Playing,available=playable(s)&&track.count>0;
        text("音乐",31,36,46,fg);
        listButton();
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
            std::snprintf(info,sizeof info,"%02d/%02d  %s",track.index+1,track.count,
                          format?track.format:"");
            text(info,20,182,109,blue);
            modeButton();
            title(track.title,track.index+1,162,fg);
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
        const bool dragging=available && length>0 && preview>=0;
        if(dragging)elapsed=int(int64_t(length)*preview/1000);
        const int pos=dragging?(seekSpan*preview+500)/1000:
            (length>0?int(int64_t(seekSpan)*elapsed/length):0);
        box(seekLeft-3,seekY-3,seekSpan+6,6,3,rail);
        if(available && length>0){
            box(seekLeft-3,seekY-3,pos+6,6,3,accent);
            dot(seekLeft+pos,seekY,dragging?12:8,accent);
        }
        char t[24];
        std::snprintf(t,sizeof t,"%02d:%02d",elapsed/60,elapsed%60);
        text(t,20,36,267,dragging?accent:muted);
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
        verticalHint(true);
    }
    // The small RGB565 palettes and index maps stay in flash. Each
    // renderer touches only its own strip and shares no scratch buffers.
    void portrait(int x,int y,bool thumb,int n,bool unavailable=false){
        constexpr int dayWidth=106,dayHeight=177;
        constexpr int thumbWidth=120,thumbHeight=88;
        static_assert(sizeof(galleryThumbs)==Namcha*thumbWidth*thumbHeight);
        static_assert(sizeof(galleryPhotos)==8*dayWidth*dayHeight);
        int w=thumb?thumbWidth:dayWidth,h=thumb?66:dayHeight;
        if(x>=left+width||x+w<=left)return;
        int a=left>x?left-x:0,b=left+width<x+w?left+width-x:w;
        // The demo strip illustrates a lighting cycle. Both Gongga angles
        // share a strip. The shader and mountain data come from the renderer.
        // An optional private pack has no distributable preview. Draw
        // an original day/night mountain icon for this entry instead.
        const bool icon=thumb?n==Namcha:galleryView.namcha;
        const int i=icon?0:n+(!thumb && galleryView.meili?4:0);
        const Pixel* pal=galleryColors+256*(thumb?i:Namcha+i);
        const auto* image=(thumb?galleryThumbs:galleryPhotos)+i*w*(thumb?thumbHeight:dayHeight)+(thumb?11*thumbWidth:0);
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
                if(icon){
                    const int phase=thumb?1:n;
                    constexpr Pixel sky[]={0x7bd1,0x3414,0x3850,0x1085};
                    constexpr Pixel sun[]={0xfed2,0xfffe,0xfb67,0xcebe};
                    const int px=u*100/w,py=v*100/h;
                    const int dx=px-77,dy=py-(phase==1?20:32);
                    color=over(sky[phase],sun[phase],py/5);
                    if(dx*dx+dy*dy<65)color=sun[phase];
                    const int slope=py-20-__builtin_abs(px-44);
                    if(slope>=0)color=slope<15?sun[phase]:px<44?rgb(0x31547c):rgb(0x192f4b);
                    if(py>53+__builtin_abs(px-82)/2)color=rgb(0x102234);
                    if(py>67+px/4)color=bg;
                }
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
    void verticalHint(bool down){
        constexpr int x=201,y=453;
        const int sign=down?1:-1;
        box(x-1,y-11,3,23,1,muted2);
        for(int t=0;t<8;++t)for(int dx:{-1,1})dot(x+dx*t,y+sign*(11-t),2,muted2);
        if(down){
            // The 20px font subset lacks 下. Keep its three strokes in
            // the same 20px advance and baseline as 上.
            box(221,y-9,18,2,0,muted2);
            box(229,y-7,2,16,0,muted2);
            for(int i=0;i<6;++i)box(232+i,y-5+(i*2+1)/3,1,2,0,muted2);
        }else text("上",20,220,y,muted2);
        text("滑返回",20,240,y,muted2);
    }
    void demoPanel(){
        text("光照演示",31,36,46,fg);
        text(galleryView.namcha?"南迦巴瓦峰":galleryView.meili?"梅里雪山":"贡嘎雪山",20,178,49,muted);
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
    void mountainRow(int row,int y){
        const bool far=row==Wide;
        const bool selected=row==(galleryView.namcha?Namcha:galleryView.meili?Meili:galleryView.far?Wide:NearPeak);
        const auto storage=rowStorage(row,galleryView);
        const bool disabled=storage!=gallery::Card::Ready;
        Pixel base=selected?rgb(0x26272b):card;
        box(28,y,424,cardHeight,24,selected?accent:base);
        if(selected)box(30,y+2,420,cardHeight-4,22,base);
        portrait(37,y+6,true,row,disabled);
        text(row==Namcha?"南迦巴瓦峰":row==Meili?"梅里雪山":far?"贡嘎远景":"贡嘎近景",28,174,y+24,disabled?muted:fg);
        Pixel label=selected?accent:muted;
        const char* subtitle=row==Namcha?"TF 卡 · 索松村":row==Meili?"内置 · 明永冰川":"TF 卡";
        if(disabled){
            if(storage==gallery::Card::Checking)subtitle="TF 卡 · 正在读取…";
            else if(storage==gallery::Card::Missing)subtitle="TF 卡 · 未找到";
            else subtitle="TF 卡 · 读取失败";
        }
        storageMark(176,y+57,row!=Meili,label,base);
        text(subtitle,18,204,y+57,label);
        checkmark(414,y+39,selected,disabled);
    }
    void mountainPanel(){
        text("选择雪山",31,36,46,fg);
        closeButton();
        const Picker layout(galleryView);
        for(int i=0;i<layout.count;i++)mountainRow(i,layout.top+i*layout.step);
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
        box(28,311,424,116,24,card);
        if(status.active){
            char clock[16];
            int sec=status.seconds;
            if(sec<0)sec=0;
            std::snprintf(clock,sizeof clock,"%02d:%02d",sec/60,sec%60);
            text("热点",20,48,334,muted);
            text(status.ap,22,136,334,fg);
            text(clock,20,366,334,blue);
            text("密码",20,48,369,muted);
            text(status.code,31,136,369,accent);
            text("浏览器",20,48,404,muted);
            text("http://192.168.4.1",22,136,404,blue);
        }else{
            dot(63,347,16,rail);center("1",20,63,347,fg);
            text("手机连接画框热点",20,98,347,fg);
            dot(63,391,16,rail);center("2",20,63,391,fg);
            text("选择 2.4 GHz Wi-Fi",20,98,391,fg);
        }
        verticalHint(false);
    }
};
}
void paint(snow::Pixel* p,int x,int width,int opacity,Page preview){
    if(!p||x<0||x>=480||width<1||width>480-x)return;
    Canvas c{p,x,width};
    const Page surface=preview==Page::None?page():preview;
    if(surface==Page::None){
        if(opacity>=255)c.gear();
        else if(opacity>0)c.fadedGear(opacity);
        return;
    }
    for(int i=0;i<480*width;++i)p[i]=bg;
    if(surface==Page::Music){c.musicPanel();return;}
    if(surface==Page::Demo){c.demoPanel();return;}
    if(surface==Page::Mountains){c.mountainPanel();return;}
    c.heading();c.lighting();c.network();
}
}
