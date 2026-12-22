// Native input replay. Mock external effects, link the production touch handler.
#include "settings.h"
#include "rotation.h"
#include "sensors.h"
#include "settings_host.h"
#include "gallery_host.h"
#include "music.h"
#include <initializer_list>

namespace music {
int reads=0,last=-1,seek=-1,level=-1;
Status status(){
    Status s{};
    s.state=State::Ready; s.count=8; s.revision=1; s.duration=120;
    return s;
}
bool entry(int i,unsigned rev,Entry&){
    assert(rev==1 && i>=0 && i<8);
    ++reads; last=i;
    return true;
}
void select(int,unsigned){assert(false && "unintended playlist selection");}
void post(Command c,int value){
    // No playback, mode changes or scans allowed during the replay.
    if(c==Command::Seek)seek=value;
    else if(c==Command::Volume)level=value;
    else assert(false && "unintended player command");
}
}

namespace {
using prefs::Page;
constexpr Page none=Page::None;
constexpr Page pages[]={Page::Settings,Page::Music,Page::Demo,Page::Mountains};
constexpr unsigned epoch=0xffffff50u; // Cross the millisecond counter wrap.
int rotation=0,checks=0,gestures=0;
bool slidesAllowed=true;

void tick(int x=-1,int y=-1,bool multi=false,bool valid=true){
    nowUs+=10000;
    prefs::sample(epoch+unsigned(nowUs/1000),valid,x>=0,multi,x,y);
    assert(prefs::action()!=prefs::Action::Tap && prefs::action()!=prefs::Action::Center);
    prefs::service();
    const auto d=prefs::drag();
    assert(d.shown>=0 && d.shown<=480);
    assert(slidesAllowed || d.page==none);
    // A renderer may disable taps before the next sensor packet is read.
    prefs::blockActions(d.page!=none);
    assert(!gallery::changes && !gallery::requests && !provision::toggles);
}

void point(int x,int y){
    int u=x,v=y;
    for(int i=0;i<rotation;++i){int old=u;u=479-v;v=old;}
    const int a=v,b=479-u;
    const uint8_t raw[]={6,uint8_t(a>>4),uint8_t(b>>4),uint8_t(((a&15)<<4)|(b&15)),0,1,0xab};
    int tx,ty;
    assert(board::point(raw,tx,ty));
    board::rotation::touch(tx,ty,rotation);
    assert(tx==x && ty==y);
    tick(tx,ty);
}

void release(Page expected,bool silent=false){
    for(int i=0;i<36;++i)tick(-1,-1,false,!silent);
    assert(!prefs::touching() && prefs::drag().page==none);
    assert(prefs::page()==expected && prefs::visible()==(expected!=none));
    ++gestures;
}

// A coordinate increases in the direction of the gesture. The mirror
// transform makes the same packet timeline cover all eight directions.
struct Stroke {
    Page page;
    bool entering;
    int start=23;
    Page from()const{return entering?none:page;}
    Page to()const{return entering?page:none;}
    void send(int dist,int cross=240)const{
        const bool positive=(page==Page::Settings || page==Page::Demo)==entering;
        const int along=positive?start+dist:479-start-dist;
        if(page==Page::Settings || page==Page::Music)point(cross,along);
        else point(along,cross);
    }
    void held(int dist)const{
        const auto d=prefs::drag();
        assert(prefs::page()==from() && prefs::touching());
        assert(d.page==page && d.shown==(entering?dist:480-dist));
        ++checks;
    }
    void begin()const{
        assert(prefs::page()==from());
        send(0);send(6);
        assert(prefs::drag().page==none);
        send(14);held(14);
    }
    void run(int distance,bool accept)const{
        begin();send(distance);held(distance);
        release(accept?to():from());
    }
};

void direction(Stroke s){
    s.begin();
    for(int d=15;d<=348;++d){
        s.send(d,240+d%3);s.held(d);
        if(d==241){ // One empty CST packet and one missing sensor read.
            tick();s.held(d);
            tick(-1,-1,false,false);s.held(d);
        }
    }
    // The last position, not peak travel, decides. Remain stationary for
    // longer than a press-and-hold and then pull back to the first contact.
    for(int i=0;i<160;++i){s.send(348);s.held(348);}
    for(int d:{200,192,191,45,0,127,191}){s.send(d);s.held(d);}
    release(s.from(),true);
    s.begin();s.send(290);s.held(290);tick(-1,-1,true);
    s.send(365);
    release(s.from());
    s.begin();s.send(303);s.held(303);prefs::cancelTouch();
    release(s.from());
    s.run(14,false); // below the tap guard, above menu slop
    s.run(191,false);
    s.run(192,true);
}

void edge(Page page){
    // End near the edge after a short stroke. Only a start position that
    // makes 192 px impossible qualifies, with a 48 px minimum displacement.
    for(bool entering:{true,false}){
        if(entering && (page==Page::Settings || page==Page::Music)){
            Stroke{page,true}.run(240,true); // Must start at top or bottom.
            continue;
        }
        Stroke{page,entering,287}.run(191,false); // 192 px is still possible
        Stroke{page,entering,421}.run(47,false); // 11 px away
        Stroke{page,entering,422}.run(47,false); // 10 px away, only 47 px moved
        Stroke{page,entering,359}.run(109,false); // 11 px from edge
        if(rotation&1)Stroke{page,entering,421}.run(48,true);
        else Stroke{page,entering,359}.run(110,true);
    }
}

void releaseTiming(){
    Stroke s{Page::Settings,true};
    s.begin();s.send(144);
    // A single empty packet at 10 ms, then silence, is not a release at 50 ms.
    tick();
    for(int i=0;i<8;i++)tick(-1,-1,false,false);
    s.held(144);
    s.send(192);
    for(int i=0;i<4;i++){tick();s.held(192);}
    tick();assert(!prefs::touching() && prefs::page()==Page::Settings);
    release(Page::Settings);
    Stroke{Page::Settings,false}.run(240,true);
    // Silence alone uses the original release debounce.
    s.begin();s.send(90);
    for(int i=0;i<10;i++)tick(-1,-1,false,false);
    s.held(90);tick(-1,-1,false,false);
    assert(!prefs::touching());
    release(none);
    std::puts("PASS two confirmed empty packets and 50 ms, single empty packet, 105 ms silence fallback");
}
void controls(){
    assert(!writes && music::level==-1 && music::seek==-1);
    Stroke{Page::Settings,true}.run(208,true);
    // Begin on the Wi-Fi toggle, slide up, reverse, and release on it.
    point(350,240);point(350,30);point(350,240);release(Page::Settings);
    slidesAllowed=false;
    point(120,166);point(230,166);point(350,1);release(Page::Settings);
    assert(prefs::brightness(128)>180); // horizontal brightness drag retained ownership
    slidesAllowed=true;
    Stroke{Page::Settings,false}.run(233,true);

    Stroke{Page::Music,true}.run(208,true);
    // Do not play when a rejected drag starts and ends on the play button.
    point(240,331);point(240,445);point(240,331);release(Page::Music);
    slidesAllowed=false;
    point(100,241);point(240,242);point(340,473);release(Page::Music);
    assert(music::seek==750);
    point(95,423);point(220,423);point(355,475);release(Page::Music);
    assert(music::level==100);
    point(290,43);point(290,43);release(Page::Music);
    assert(music::reads==5 && music::last==4);
    point(350,140);point(237,140);point(124,140);release(Page::Music);
    assert(music::reads==8 && music::last==7);
    slidesAllowed=true;
    // Drag the list down and abort, then dismiss without selecting a row.
    point(235,105);point(235,340);point(235,180);release(Page::Music);
    assert(music::reads==8);
    point(235,105);point(235,355);release(none);
    assert(music::reads==8 && music::seek==750 && music::level==100);
}
}

int main(){
    prefs::init(true);
    for(rotation=0;rotation<4;++rotation){
        for(auto page:pages){
            direction({page,true});
            direction({page,false});
            edge(page);
        }
        std::printf("PASS %d degrees: four pages both directions, 191 vs 192 px, short-edge rule\n",rotation*90);
    }
    std::puts("PASS hold, reversal, release position, missing packets, multitouch abort, sleep cancel");
    rotation=0;
    releaseTiming();
    controls();
    std::puts("PASS Wi-Fi, brightness, seek, volume, playlist paging, no unintended actions");
    std::printf("PASS %d gestures and %d exact finger-to-menu positions, silent host replay\n",gestures,checks);
}
