#include "settings.h"
#include "rotation.h"
#include "sensors.h"
#include "settings_host.h"
#include "gallery_host.h"
#include "music.h"
#include <cstring>
#include <vector>
#include <algorithm>
using namespace prefs;
// Host-only mock. No decoder, files, I2S or audio output are linked.
namespace music {
Status test{};
int starts=0,pauses=0,stops=0,scans=0,seq=0;
Status status(){return test;}
void post(Command c,int v){
    switch(c){
        case Command::Stop:++stops;test.state=State::Ready;break;
        case Command::Rescan:++scans;break;
        case Command::Volume:test.volume=v;break;
        case Command::Next:++seq;break;
        case Command::Previous:--seq;break;
        case Command::PlayPause:
            if(v){assert(test.state==State::Ready||test.state==State::Paused);++starts;test.state=State::Playing;}
            else {assert(test.state==State::Playing);++pauses;test.state=State::Paused;}
            break;
    }
}
}
using P=snow::Pixel;
int taps=0,longPress=0,opens=0;
bool clockOn=false;
unsigned epoch=0xfffffe00u;
void tick(int x=-1,int y=-1,bool multi=false,bool valid=true){
    nowUs+=10000;
    clockShown(clockOn);
    sample(epoch+unsigned(nowUs/1000),valid,x>=0,multi,x,y);
    if(action()==Action::Open){clockOn=false;++opens;}
    if(action()==Action::Tap){clockOn=!clockOn;++taps;}
    if(action()==Action::Center)++longPress;
    service();brightness(128);
}
void idle(int ticks=14){for(int i=0;i<ticks;i++)tick(-1,-1,false,false);}
void tap(int x,int y){tick(x,y);tick(x,y);idle();}
void swipe(){
    tick(240,20);tick(239,48);tick(241,89);tick(238,164);idle();
}
void screenshot(const char* name){
    std::vector<P> whole(480*480,0x0862);
    paint(whole.data(),0,480);
    for(int x=0;x<480;x+=20){
        std::vector<P> p(480*20+2,0x0862);
        paint(p.data()+1,x,20);
        assert(p.front()==0x0862 && p.back()==0x0862);
        for(int y=0;y<480;y++)for(int j=0;j<20;j++)
            assert(p[1+y*20+j]==whole[y*480+x+j]);
    }
    FILE* f=std::fopen(name,"wb");assert(f);
    std::fputs("P6\n480 480\n255\n",f);
    for(P p:whole){
        unsigned r=p>>11,g=(p>>5)&63,b=p&31;
        std::fputc((r<<3)|(r>>2),f);std::fputc((g<<2)|(g>>4),f);std::fputc((b<<3)|(b>>2),f);
    }
    std::fclose(f);
}
void playerTest(){
    using namespace music;
    test.state=State::Ready;test.index=0;test.count=8;test.duration=243;
    std::strcpy(test.title,"山野之歌");
    std::strcpy(test.format,"MP3");
    auto swipeUp=[](){tick(240,453);tick(247,403);tick(244,357);tick(240,331);};
    tick(240,399);tick(423,300);idle(40);
    assert(!visible());
    swipeUp();
    for(int i=0;i<140;i++)tick(240,331,false,i%7==0);
    idle(15);
    tap(240,331); // too soon after release
    idle(30);
    assert(visible() && starts==0 && pauses==0 && stops==0);
    screenshot("settings-music.ppm");
    tick(240,331);idle(15); // unconfirmed phantom
    tick(240,331);tick(240,331,true);idle(15);
    tick(240,331);tick(256,331);tick(240,331);idle(15);
    tick(240,398);tick(240,331);idle(15);
    for(int i=0;i<160;i++)tick(240,331);
    idle(15);
    assert(starts==0 && longPress==1);
    tick(240,331);tick(240,331);test.index=1;idle();
    assert(starts==0);
    tap(369,331);assert(seq==1);
    tap(111,331);assert(seq==0);
    for(int i=93;i<=355;i++)tick(i,423);
    idle(18);assert(test.volume==100 && starts==0);
    tap(93,423);assert(test.volume==0 && starts==0);
    tap(124,423);assert(test.volume==12 && starts==0);
    tap(240,331);assert(starts==1 && test.state==State::Playing);
    test.elapsed=92;std::strcpy(test.title,"风吹雪峰公路上的月光 · 远方的回声");tick();
    screenshot("settings-music-playing.ppm");
    tap(240,331);assert(pauses==1 && test.state==State::Paused);
    std::strcpy(test.title,"未知标题🎵");tick();
    screenshot("settings-music-fallback.ppm");
    tap(240,331);assert(starts==2);
    tap(422,46);assert(stops==1 && !visible());
    test.state=State::NoCard;
    swipeUp();idle(30);assert(scans==1 && starts==2);
    screenshot("settings-music-nocard.ppm");
    tap(240,331);assert(scans==2 && starts==2);
    // A scan completing mid-gesture cannot convert a refresh into Play.
    tick(240,331);tick(240,331);test.state=State::Ready;idle(30);
    assert(starts==2);
    tap(422,46);test.state=State::Empty;
    swipeUp();idle(30);assert(scans==3 && stops==2);
    screenshot("settings-music-empty.ppm");
    test.state=State::Scanning;tick();
    screenshot("settings-music-scan.ppm");
    test.state=State::Error;tick();
    screenshot("settings-music-error.ppm");
    std::strcpy(test.format,"AV3A");tick();
    screenshot("settings-music-av3a.ppm");
    tap(422,46);
    assert(!visible() && stops==3 && starts==2 && pauses==1);
    std::puts("player mock passed: isolated start, swipe/hold/multitouch, state races, volume, skip, close, rescans");
}
// Exercise the entire path from a native CST9220 packet to the UI.
// Use the logical edge currently facing the user for both swipes.
// Both side swipes start on the mountain, not only at the edge. No real
// renderer resources, audio output or TF reads are used by this mock.
void sideMenus(){
    auto right=[](){tick(150,213);tick(184,216);tick(244,211);idle();};
    auto left=[](){tick(355,184);tick(319,181);tick(241,181);idle();};
    const int plays=music::starts;
    const int settings=provision::toggles;
    using Card=gallery::Card;
    clockOn=true;
    auto &g=gallery::fake;
    assert(!visible()&&!g.far&&!g.demo);
    tick(131,217);tick(222,217,true);tick(300,217);idle();assert(!visible());
    tick(148,214);tick(218,218);idle();assert(!visible());
    tick(184,260);tick(285,317);idle();assert(!visible());
    tick(30,339);tick(197,339);tick(387,339);tick(388,340);idle();
    assert(visible()&&!clockOn&&!canPreview()&&!g.demo&&!gallery::changes);
    screenshot("gallery-demo-off.ppm");
    left();assert(!visible()&&canPreview()&&!g.demo);
    right();tap(357,339);
    assert(!visible()&&g.demo&&gallery::changes==1);
    right();screenshot("gallery-demo-on.ppm");
    tap(421,45);assert(!visible()&&g.demo);
    right();tap(160,332);assert(!visible()&&!g.demo&&gallery::changes==2);
    left();assert(visible());screenshot("gallery-near.ppm");
    right();assert(!visible()&&!g.far&&!gallery::requests);
    left();
    for(int y:{79,184,191,296,303,408}){
        tap(225,y);assert(visible()&&!gallery::requests);
    }
    tap(79,351);assert(!visible()&&g.far&&!g.meili&&gallery::requests==1);
    left();screenshot("gallery-far.ppm");
    tap(314,213);assert(!visible()&&!g.far&&!g.meili&&gallery::requests==2);
    left();
    for(auto state:{Card::Checking,Card::Missing,Card::Error}){
        unsigned previous=revision();g.card=state;tick();
        assert(revision()>previous);
        tap(307,315);
        assert(visible()&&!g.far&&gallery::requests==2);
        screenshot(state==Card::Missing?"gallery-missing.ppm":
            state==Card::Error?"gallery-error.ppm":"gallery-checking.ppm");
    }
    // A card becoming unavailable before release must not select the far view.
    g.card=Card::Ready;tick(277,352);g.card=Card::Error;idle();
    assert(visible()&&!g.far&&gallery::requests==2);
    // Meili and wide failures are independent while the menu is displayed.
    g.card=Card::Ready;tick();
    for(auto state:{Card::Checking,Card::Missing,Card::Error}){
        unsigned previous=revision();g.meiliCard=state;tick();
        assert(revision()>previous);
        tap(240,138);assert(visible()&&!g.meili&&!g.far&&gallery::requests==2);
        screenshot(state==Card::Missing?"gallery-meili-missing.ppm":
            state==Card::Error?"gallery-meili-error.ppm":"gallery-meili-checking.ppm");
    }
    g.meiliCard=Card::Ready;tick(240,138);g.meiliCard=Card::Error;idle();
    assert(visible()&&!g.meili&&gallery::requests==2);
    g.card=Card::Missing;g.meiliCard=Card::Missing;tick();
    screenshot("gallery-no-files.ppm");
    g.meiliCard=Card::Ready;tick();
    tap(240,138);assert(!visible()&&g.meili&&!g.far&&gallery::requests==3);
    g.card=Card::Missing;
    left();screenshot("gallery-meili-only.ppm");tap(240,250);
    assert(!visible()&&!g.meili&&!g.far&&gallery::requests==4);
    left();tap(240,112);assert(!visible()&&g.meili&&!g.far&&gallery::requests==5);
    g.card=Card::Ready;left();screenshot("gallery-meili.ppm");tap(422,46);assert(!visible());
    right();screenshot("gallery-meili-demo-off.ppm");tap(396,336);
    assert(!visible()&&g.demo&&gallery::changes==3);
    right();screenshot("gallery-meili-demo-on.ppm");tap(396,336);
    assert(!visible()&&!g.demo&&gallery::changes==4);
    left();tap(408,361);assert(!visible()&&g.far&&!g.meili&&gallery::requests==6);
    g.meiliCard=Card::Missing;
    left();tap(240,138);assert(visible()&&!g.meili&&gallery::requests==6);
    tap(240,345);assert(!visible()&&g.far&&gallery::requests==7);
    g.meiliCard=Card::Ready;
    assert(music::starts==plays && provision::toggles==settings);
    puts("gallery: 3 models, gutters, Meili and Wide each handle independent TF states, 2 demo strips, L/R any start, threshold, diagonal, multitouch, no release leak, reverse back, tap, TF change, clean dismissal OK");
}
void rotatedGestures(){
    music::test.state=music::State::Ready;
    music::test.count=1;
    const int starts=music::starts;
    for(int q=0;q<4;++q){
        auto point=[&](int a,int b){
            int u=a,v=b;
            for(int j=0;j<q;++j){int old=u;u=479-v;v=old;}
            int tx=v,ty=479-u,x,y;
            uint8_t raw[15]={6,uint8_t(tx>>4),uint8_t(ty>>4),
                             uint8_t((tx&15)<<4|(ty&15)),0,1,0xab};
            assert(board::point(raw,x,y));
            board::rotation::touch(x,y,q);
            assert(x==a&&y==b);
            tick(x,y);
        };
        const bool prevDemo=gallery::fake.demo,prevFar=gallery::fake.far;
        point(110,229);point(254,221);idle();assert(visible());
        point(384,337);idle();assert(!visible()&&gallery::fake.demo!=prevDemo);
        point(369,321);point(112,328);idle();assert(visible());
        point(240,prevFar?249:326);idle();assert(!visible()&&gallery::fake.far!=prevFar&&!gallery::fake.meili);
        point(369,321);point(112,328);idle();assert(visible());
        point(240,123);idle();assert(!visible()&&!gallery::fake.far&&gallery::fake.meili);
        point(240,15);
        assert(touching());
        point(240,126);idle(30);assert(visible()&&!touching());
        point(430,166);idle();assert(brightness(128)>240);
        point(422,46);idle();assert(!visible());
        point(240,450);point(240,331);idle(40);
        assert(visible()&&music::starts==starts);
        point(124,423);idle();assert(music::test.volume==12);
        point(422,46);idle();assert(!visible()&&music::starts==starts);
    }
    std::puts("four orientations: CST9220, all four swipes, brightness, volume, close and no accidental start OK");
}
int main(){
    init(true);
    tick(128,180);assert(touching());
    cancelTouch();idle();
    assert(!touching() && taps==0 && !clockOn);
    puts("PASS pending touch cancelled at power-key screen off.");
    for(int i=0;i<31;++i)tick(128,180,false,i%7==0);
    idle();
    assert(taps==1 && clockOn);
    tap(419,55);
    assert(visible() && !clockOn && opens==1);
    screenshot("settings-idle.ppm");
    for(int x=40;x<=450;x+=5)tick(x,166);
    idle();
    assert(brightness(128)==255 && writes==0);
    idle(90);
    assert(writes==1 && setting==100);
    tap(40,166);
    assert(brightness(128)==13);
    tap(307,166);idle(90);
    assert(writes==2);
    auto v=brightness(128);
    assert(v>160 && v<190);
    tap(338,250);
    assert(provision::s.active && provision::toggles==1);
    auto r=revision();
    --provision::s.seconds;tick();
    assert(revision()>r);
    screenshot("settings-hotspot-demo.ppm");
    tap(338,248);assert(provision::s.active);
    idle(100);tap(338,250);
    assert(!provision::s.active && provision::toggles==2);
    provision::s.synced=true;provision::s.connected=true;tick();
    screenshot("settings-connected.ppm");
    for(int i=0;i<170;i++)tick(332,250);
    idle();
    assert(!longPress && !provision::s.active);
    tap(422,46);
    assert(!visible() && taps==1);
    init(true);assert(brightness(128)==v);
    for(int i=0;i<200;i++)tick(242,233,false,i%7==0);
    idle();assert(longPress==1 && !visible() && taps==1);
    tick(243,13);tick(244,14,true);tick(245,112);idle();
    assert(!visible());
    swipe();
    assert(visible() && brightness(128)==v && opens==2);
    tap(280,105);idle(90);
    assert(brightness(128)==128 && brightness(54)==54 && (setting&256));
    tap(422,43);tap(231,46);tap(245,47);
    assert(visible() && opens==3 && taps==2);
    failWrite=true;
    tap(382,114);idle(90);
    assert(brightness(54)==v);
    screenshot("settings-unsaved.ppm");
    tap(422,46);playerTest();sideMenus();rotatedGestures();
    std::puts("settings: display, debounce, multitouch, tap/center/swipe/double, slider, delayed NVS, toggle, failure, 20-column bounds passed");
}
