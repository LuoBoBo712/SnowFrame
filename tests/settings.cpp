#include "settings.h"
#include "panel.h"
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
int seeks=0,lastSeek=-1;
bool deferSeek=false;
int starts=0,pauses=0,stops=0,scans=0,seq=0,commands=0;
Status status(){return test;}
int listReads=0,selected=-1;
bool stale=false;
bool entry(int i,unsigned rev,Entry& out){
    assert(rev==test.revision && i>=0 && i<test.count);
    ++listReads;
    if(stale)return false;
    const char* titles[]={"山野之歌","风吹雪峰","月光下的山谷","晨雾 · 明永冰川","星河与远山",
                          "Journey to the ridge","云海 🎧 音乐","最后的光"};
    const char* codecs[]={"WAV","MP3","FLAC","M4A","AAC"};
    std::strcpy(out.title,titles[i%8]);std::strcpy(out.format,codecs[i%5]);
    if(i==6)std::memset(out.title+std::strlen(out.title),'Z',sizeof out.title-std::strlen(out.title));
    return true;
}
void select(int index,unsigned rev){
    assert(rev==test.revision && index>=0 && index<test.count);
    ++commands;selected=test.index=index;
}
void post(Command c,int v){
    ++commands;
    switch(c){
        case Command::Select:assert(false);break;
        case Command::SetMode:assert(v>=0 && v<=3);test.mode=Mode(v);break;
        case Command::Stop:++stops;test.state=State::Ready;break;
        case Command::Rescan:++scans;break;
        case Command::Volume:test.volume=v;break;
        case Command::Seek:
            assert(v>=0 && v<=1000 && test.duration>0 && test.count>0);
            assert(test.state==State::Playing||test.state==State::Paused||test.state==State::Ready);
            ++seeks;lastSeek=v;
            if(!deferSeek){
                test.elapsed=int(int64_t(v)*test.duration/1000);
                ++test.seekSerial;
            }
            break;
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
// Drag coordinates belong to the moving sheet. Only the settled release
// may change which set of controls owns a tap.
void held(Page sheet,int shown,bool closing=false){
    auto d=drag();
    assert(touching() && d.page==sheet && d.shown==shown);
    assert(page()==(closing?sheet:Page::None) && visible()==closing);
    assert(!canPreview());
}
void swipe(){
    tick(240,20);tick(239,48);held(Page::Settings,28);
    tick(241,89);tick(238,232);held(Page::Settings,212);idle();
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
    auto swipeUp=[](){
        tick(240,453);tick(247,403);held(Page::Music,50);
        tick(244,357);tick(240,331);tick(240,238);held(Page::Music,215);
    };
    tick(240,399);tick(423,300);idle(40);
    assert(!visible());
    // A partial reveal held over the play icon must roll back silently.
    tick(240,453);tick(240,331);
    for(int i=0;i<140;i++)tick(240,331,false,i%7==0);
    held(Page::Music,122);idle(30);
    assert(!visible() && !starts && !pauses && !stops);
    swipeUp();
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
    // The actual progress rail must cross the midpoint while in the background.
    auto pastHalf=[](){
        std::vector<P> pixels(480*480);
        paint(pixels.data(),0,480);
        return pixels[241*480+240]==pixels[241*480+50];
    };
    assert(!pastHalf());
    const int playing=commands;
    tap(422,46);assert(!visible() && test.state==State::Playing);
    const unsigned hidden=revision();
    test.elapsed=167;idle(30);
    assert(revision()==hidden);
    swipeUp();idle(30);
    assert(visible() && pastHalf() && test.state==State::Playing && commands==playing);
    tap(240,331);assert(pauses==1 && test.state==State::Paused);
    const int paused=commands;
    tick(240,207);tick(240,398);held(Page::Music,289,true);idle(); // 191 px
    assert(visible() && commands==paused);
    tick(240,207);tick(240,399);held(Page::Music,288,true);idle(30); // 192 px
    assert(!visible());
    swipeUp();idle(30);
    assert(visible() && test.state==State::Paused && commands==paused && pastHalf());
    std::strcpy(test.title,"未知标题🎵");tick();
    screenshot("settings-music-fallback.ppm");
    tap(240,331);assert(starts==2);
    tap(370,76);tap(371,77);assert(visible());
    tap(371,76);assert(stops==0 && !visible() && test.state==State::Playing);
    test.state=State::NoCard;
    swipeUp();idle(30);assert(scans==1 && starts==2);
    screenshot("settings-music-nocard.ppm");
    tap(240,331);assert(scans==2 && starts==2);
    // A scan completing mid-gesture cannot convert a refresh into Play.
    tick(240,331);tick(240,331);test.state=State::Ready;idle(30);
    assert(starts==2);
    tap(422,46);test.state=State::Empty;
    swipeUp();idle(30);assert(scans==3 && stops==0);
    screenshot("settings-music-empty.ppm");
    test.state=State::Scanning;tick();
    screenshot("settings-music-scan.ppm");
    test.state=State::Error;tick();
    screenshot("settings-music-error.ppm");
    std::strcpy(test.format,"AV3A");tick();
    screenshot("settings-music-av3a.ppm");
    tap(422,46);
    assert(!visible() && stops==0 && starts==2 && pauses==1);
    std::puts("player mock passed: isolated start, swipe/hold/multitouch, state races, volume, skip, close, rescans");
}
// Exercise the entire path from a native CST9220 packet to the UI.
// Use the logical edge currently facing the user for both swipes.
// Both side swipes start on the mountain, not only at the edge. No real
// renderer resources, audio output or TF reads are used by this mock.
void sideMenus(){
    auto right=[](){tick(150,213);tick(184,216);tick(244,211);tick(350,211);idle();};
    auto left=[](){tick(355,184);tick(319,181);tick(241,181);tick(155,181);idle();};
    const int plays=music::starts;
    const int settings=provision::toggles;
    using Card=gallery::Card;
    clockOn=true;
    auto &g=gallery::fake;
    assert(!visible()&&!g.far&&!g.demo);
    tick(131,217);tick(222,217,true);tick(300,217);idle();assert(!visible());
    tick(148,214);tick(218,218);idle();assert(!visible());
    tick(184,260);tick(285,317);idle();assert(!visible());
    tick(30,339);tick(197,339);held(Page::Demo,167);
    tick(387,339);tick(388,340);held(Page::Demo,358);idle();
    assert(visible()&&!clockOn&&!canPreview()&&!g.demo&&!gallery::changes);
    screenshot("gallery-demo-off.ppm");
    left();assert(!visible()&&canPreview()&&!g.demo);
    right();tap(357,339);
    assert(!visible()&&g.demo&&gallery::changes==1);
    right();screenshot("gallery-demo-on.ppm");
    tap(421,45);assert(!visible()&&g.demo);
    right();tap(160,332);assert(!visible()&&!g.demo&&gallery::changes==2);
    const int probes=gallery::probes,rescans=music::scans;
    left();assert(visible());screenshot("gallery-near.ppm");
    assert(gallery::probes==probes && music::scans==rescans);
    right();assert(!visible()&&!g.far&&!gallery::requests);
    left();
    for(int y:{142,147,210,215,278,283,346,351,414,430}){
        tap(225,y);assert(visible()&&!gallery::requests);
    }
    tap(79,277);assert(!visible()&&g.far&&!g.meili&&gallery::requests==1);
    left();screenshot("gallery-far.ppm");
    tap(314,189);assert(!visible()&&!g.far&&!g.meili&&gallery::requests==2);
    left();
    for(auto state:{Card::Checking,Card::Missing,Card::Error}){
        unsigned previous=revision();g.card=state;tick();
        assert(revision()>previous);
        tap(307,244);
        assert(visible()&&!g.far&&gallery::requests==2);
        screenshot(state==Card::Missing?"gallery-missing.ppm":
            state==Card::Error?"gallery-error.ppm":"gallery-checking.ppm");
    }
    // A card becoming unavailable before release must not select the far view.
    g.card=Card::Ready;tick(277,265);g.card=Card::Error;idle();
    assert(visible()&&!g.far&&gallery::requests==2);
    // Move back to the internal scene. A close-card scan must not be
    // mistaken for the old Meili TF probe.
    tap(240,138);assert(!visible()&&g.meili&&!g.far&&gallery::requests==3);
    left();
    assert(gallery::probes==probes+1 && music::scans==rescans);
    g.card=Card::Ready;tick();
    for(auto state:{Card::Checking,Card::Missing,Card::Error}){
        unsigned previous=revision();g.closeCard=state;tick();
        assert(revision()>previous);
        tap(240,209);assert(visible()&&g.meili&&!g.far&&gallery::requests==3);
        screenshot(state==Card::Missing?"gallery-near-missing.ppm":
            state==Card::Error?"gallery-near-error.ppm":"gallery-near-checking.ppm");
    }
    g.closeCard=Card::Ready;tick(240,209);g.closeCard=Card::Error;idle();
    assert(visible()&&g.meili&&gallery::requests==3);
    gallery::worlds.fill(Card::Missing);g.card=g.closeCard=Card::Missing;tick();
    screenshot("gallery-no-files.ppm");
    gallery::worlds.fill(Card::Ready);g.card=g.closeCard=Card::Ready;tick();
    screenshot("gallery-public.ppm");
    gallery::worlds.fill(Card::Missing);g.card=g.closeCard=Card::Missing;tick();
    // Reopening after an unmounted card retries the mount exactly once.
    const auto oldState=music::test.state;
    music::test.state=music::State::NoCard;
    right();assert(!visible());
    left();idle(60);assert(visible());
    assert(gallery::probes==probes+2 && music::scans==rescans+1);
    music::test.state=oldState;
    for(int y:{205,247,308,369}){
        tap(240,y);assert(visible()&&g.meili&&gallery::requests==3);
    }
    gallery::worlds.fill(Card::Checking);g.card=g.closeCard=Card::Checking;tick();
    screenshot("gallery-meili-only.ppm");
    g.closeCard=Card::Ready;tick();tap(240,187);
    assert(!visible()&&!g.meili&&!g.far&&gallery::requests==4);
    left();tap(240,112);assert(!visible()&&g.meili&&!g.far&&gallery::requests==5);
    g.card=Card::Ready;gallery::worlds.fill(Card::Ready);left();screenshot("gallery-meili.ppm");tap(422,46);assert(!visible());
    right();screenshot("gallery-meili-demo-off.ppm");tap(396,336);
    assert(!visible()&&g.demo&&gallery::changes==3);
    right();screenshot("gallery-meili-demo-on.ppm");tap(396,336);
    assert(!visible()&&!g.demo&&gallery::changes==4);
    left();tap(408,244);assert(!visible()&&g.far&&!g.meili&&gallery::requests==6);
    g.closeCard=Card::Missing;
    left();tap(240,209);assert(visible()&&!g.meili&&gallery::requests==6);
    tap(240,244);assert(!visible()&&g.far&&gallery::requests==7);
    g.closeCard=Card::Ready;
    left();
    for(auto state:{Card::Checking,Card::Missing,Card::Error}){
        unsigned before=revision();
        gallery::worlds[0]=state;tick();assert(revision()>before);
        tap(303,308);assert(visible()&&g.far&&g.scene!=4&&gallery::requests==7);
        if(state==Card::Missing)screenshot("gallery-everest-missing.ppm");
    }
    gallery::worlds[0]=Card::Ready;tick(210,340);gallery::worlds[0]=Card::Missing;idle();
    assert(visible()&&g.far&&g.scene!=4&&gallery::requests==7);
    gallery::worlds[0]=Card::Ready;tick(210,308);gallery::worlds[0]=Card::Error;idle();
    assert(visible()&&g.scene!=4&&gallery::requests==7);
    gallery::worlds[0]=Card::Ready;tick();tap(210,308);
    assert(!visible()&&g.scene==4&&!g.far&&!g.meili&&gallery::requests==8);
    left();screenshot("gallery-everest.ppm");right();
    right();screenshot("gallery-everest-demo-off.ppm");tap(396,336);
    assert(!visible()&&g.demo&&gallery::changes==5);
    right();screenshot("gallery-everest-demo-on.ppm");tap(396,336);
    assert(!visible()&&!g.demo&&gallery::changes==6);
    // Walk all seven pages. A fresh left swipe must reopen at the
    // selected scene, including across non-contiguous scene IDs.
    int expectedRequests=gallery::requests;
    for(int slot=0;slot<31;++slot){
        left();
        if(slot && slot%5==0)tap(340,46);
        if(slot==30){
            for(int y:{170,250,310,379}){
                tap(225,y);
                assert(visible() && gallery::requests==expectedRequests);
            }
        }
        const int id=slot==0?2:slot==1?0:slot==2?1:slot+1;
        tap(225,111+(slot%5)*68);
        ++expectedRequests;
        assert(!visible() && g.scene==id && gallery::requests==expectedRequests);
        // Rendering checks all title glyphs and the image bounds for every scene.
        std::vector<P> pixels(480*480);
        right();paint(pixels.data(),0,480);left();
        assert(!visible());
    }
    left();tap(340,46);tap(216,46); // last -> first -> last
    tap(225,111);assert(!visible() && g.scene==31);
    left();tap(340,46);tap(225,111);assert(!visible() && g.scene==2);
    left();tap(216,46);tap(225,111);assert(!visible() && g.scene==31);
    left();tap(340,46);tap(225,111);assert(!visible() && g.scene==2);
    assert(music::starts==plays && provision::toggles==settings);
    puts("gallery: 31 scenes, seven pages, wrap, partial last page, no-card states, demo strips, swipe, tap and cancellation OK");
}
// Simulate a stalled render task: a tap, hide and reopen may all arrive
// before the next service() call. The old tap must not reach the player.
void pendingPlayerKeys(){
    using namespace music;
    test.count=3;test.state=State::Ready;
    tick(240,450);tick(240,230);idle(30);assert(visible());
    const int before=commands;
    auto input=[](int x,int y,int ms=10){
        nowUs+=1000*ms;
        sample(epoch+unsigned(nowUs/1000),true,x>=0,false,x,y);
    };
    auto press=[&](int x,int y){input(x,y);input(x,y);input(-1,-1,110);};
    for(auto state:{State::Ready,State::Paused,State::Playing}){
        test.state=state;tick();
        for(int x:{240,111,369,310,180,340}){
            press(x,x==310?423:(x==180 || x==340)?241:331);
            if(x<300)press(422,46);
            else {input(222,200);input(222,410);input(-1,-1,110);}
            assert(canPreview());
            input(237,450);input(237,230);input(-1,-1,110);
            service();idle(30);
            assert(visible() && commands==before && test.state==state);
        }
    }
    tap(422,46);assert(!visible() && commands==before);
    std::puts("player: background progress, pause/resume and queued input cancellation on rapid hide/reopen OK");
}
void seekTests(){
    using namespace music;
    test.state=State::Ready;test.index=0;test.count=3;
    test.duration=257;test.elapsed=0;
    std::strcpy(test.title,"山野之歌");std::strcpy(test.format,"FLAC");
    const int plays=starts, ps=pauses, stopped=stops, vol=test.volume;
    auto open=[](){tick(240,453);tick(240,230);idle(30);assert(visible());};
    auto filled=[](int x){
        std::vector<P> panel(480*480);
        paint(panel.data(),0,480);
        return panel[241*480+x]==panel[241*480+40];
    };
    open();
    int before=commands;
    tick(240,241);idle(); // one isolated packet
    assert(!filled(230));
    tick(50,241);tick(180,241);tick(210,241,true);tick(220,241);idle();
    tick(50,241);tick(140,241);cancelTouch();idle(30); // screen off
    tick(120,241);tick(131,270);tick(188,241);idle(); // vertical first
    tick(70,241);tick(249,241);++test.index;idle();
    tick(70,241);tick(249,241);test.state=State::Playing;idle();
    tick(70,241);tick(249,241);test.duration=0;idle();
    tick(100,241);tick(220,241);idle();tap(230,241);
    test.duration=257;test.count=0;tick();tap(240,241);
    test.count=3;test.state=State::Error;tick();tap(230,241);
    test.state=State::Ready;tick();
    tap(23,241);tap(457,241);tap(240,217);tap(240,265);
    tick(230,241);tick(237,313);held(Page::Music,408,true);
    tick(237,453);idle(); // vertical return starts on rail
    assert(!visible() && commands==before);
    open();
    tap(24,218);assert(lastSeek==0);
    tap(456,264);assert(lastSeek==1000);
    tap(240,241);assert(lastSeek==500);
    assert(commands==before+3 && test.state==State::Ready);
    // A brief silent gap and interleaved empty reports must not send a seek.
    tick(240,241);tick(170,241);tick();idle(3);
    tick(98,243);idle(6);tick(15,340);idle();
    assert(visible() && commands==before+4 && lastSeek==0);
    test.state=State::Paused;tick();
    tick(46,241);tick(65,241);
    for(int x=65;x<=420;++x)tick(x,240);
    tick(479,430);assert(commands==before+4);
    idle();assert(lastSeek==1000 && commands==before+5 && test.state==State::Paused);
    test.state=State::Playing;test.elapsed=25;tick();
    deferSeek=true;
    unsigned rev=revision();
    tick(70,241);tick(140,241);
    assert(revision()!=rev && !filled(160));
    tick(340,241);assert(filled(320) && !filled(360));
    screenshot("settings-music-seek.ppm");
    idle(35);
    assert(filled(320) && !filled(360) && test.elapsed==25);
    assert(commands==before+6 && lastSeek==750 && test.state==State::Playing);
    ++test.seekSerial;test.elapsed=162;tick();
    assert(!filled(320) && filled(260)); // follow actual reported position
    tap(380,241);assert(lastSeek==850 && filled(350));
    idle(100);assert(!filled(350)); // missing acknowledgement times out
    deferSeek=false;
    assert(starts==plays && pauses==ps && stops==stopped && test.volume==vol);
    tap(422,46);assert(!visible() && commands==before+7);
    puts("seek: endpoints, taps, live preview, release once, delayed ack and timeout, status changes, dropped packets, multitouch, sleep and return passed");
}
void playlistTest(){
    using namespace music;
    const int plays=starts, paused=pauses, stopped=stops, seeksBefore=seeks, vol=test.volume;
    test={};test.count=8;test.index=2;test.state=State::Playing;test.duration=257;test.elapsed=103;
    std::strcpy(test.title,"月光下的山谷");std::strcpy(test.format,"FLAC");
    const int cmds=commands;
    auto open=[](){tick(240,453);tick(240,230);idle(30);assert(visible());};
    auto list=[](){tap(304,46);};
    auto mode=[](){tap(380,109);};
    open();
    assert(test.mode==Mode::Once);
    mode();assert(test.mode==Mode::RepeatOne);screenshot("settings-mode-one.ppm");
    mode();assert(test.mode==Mode::RepeatAll);screenshot("settings-mode-all.ppm");
    mode();assert(test.mode==Mode::Shuffle);screenshot("settings-mode-shuffle.ppm");
    mode();assert(test.mode==Mode::Once && commands==cmds+4);
    list();assert(listReads==5);
    screenshot("settings-playlist.ppm");
    const unsigned shown=revision();++test.elapsed;idle(50);
    assert(listReads==5 && revision()==shown); // no repeated catalogue reads
    tap(82,426);assert(listReads==5);
    tick(200,115);idle(); // lone unconfirmed packet
    tick(200,114);tick(200,114,true);idle();
    tick(200,114);tick(260,122);idle();
    tick(200,114);tick(200,114);cancelTouch();idle(30);
    assert(selected==-1 && commands==cmds+4);
    tick(300,331);tick(225,333);tick(141,339);idle(); // exactly one page
    assert(listReads==8 && selected==-1);
    screenshot("settings-playlist-last.ppm");
    tap(380,426);tap(109,355);assert(listReads==8 && selected==-1);
    tick(85,245);tick(225,245);idle();
    assert(listReads==13 && test.volume==12 && seeks==seeksBefore);
    tap(397,426);assert(listReads==16);
    tap(190,233);assert(selected==7 && commands==cmds+5 && test.state==State::Playing);
    list();assert(listReads==19); // opens on selected page
    tap(56,46);mode();assert(test.mode==Mode::RepeatOne);
    test.state=State::Paused;tick();list();tap(80,426);tap(139,174);
    assert(selected==1 && test.state==State::Paused);
    list();tick(238,120);tick(238,125);++test.revision;idle();assert(selected==1);
    // A partial page read during a rescan must never become an actionable list.
    stale=true;list();stale=false;tap(150,110);assert(selected==1);
    list();tick(240,170);tick(242,271);held(Page::Music,379,true);
    tick(242,371);idle();assert(!visible() && selected==1);
    test.state=State::Ready;open();list();tap(180,110);assert(selected==0);
    list();tap(422,46);assert(!visible() && selected==0);
    test.count=96;test.index=95;open();list();tap(200,236);assert(selected==0);
    tap(99,426);tap(200,357);assert(selected==94);
    test.count=1;test.index=0;tick();list();tap(422,46);
    assert(!visible() && starts==plays && pauses==paused && stops==stopped &&
           seeks==seeksBefore && test.volume==vol);
    puts("playlist: 4 modes, selected page, 96 tracks, arrow and swipe paging, stale revision, no playback commands, full and strip rendering OK");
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
        point(110,229);point(254,221);held(Page::Demo,144);
        point(320,221);held(Page::Demo,210);idle();assert(visible());
        point(384,337);idle();assert(!visible()&&gallery::fake.demo!=prevDemo);
        point(369,321);point(112,328);held(Page::Mountains,257);idle();assert(visible());
        point(240,prevFar?202:244);idle();assert(!visible()&&gallery::fake.far!=prevFar&&!gallery::fake.meili);
        point(369,321);point(112,328);idle();assert(visible());
        point(240,123);idle();assert(!visible()&&!gallery::fake.far&&gallery::fake.meili);
        point(369,321);point(112,328);idle();assert(visible());
        point(240,372);idle();assert(!visible()&&gallery::fake.scene==5&&!gallery::fake.meili);
        point(240,15);
        assert(touching());
        point(240,126);held(Page::Settings,111);point(240,226);idle(30);
        assert(visible()&&!touching());
        point(430,166);idle();assert(brightness(128)>240);
        point(422,46);idle();assert(!visible());
        point(240,450);point(240,331);held(Page::Music,119);point(240,230);idle(40);
        assert(visible()&&music::starts==starts);
        const auto mode=music::test.mode;
        point(381,107);point(382,109);idle();
        assert(int(music::test.mode)==(int(mode)+1)%4);
        const int reads=music::listReads;
        point(304,44);point(305,45);idle();
        assert(music::listReads==reads+1);
        point(60,44);point(60,45);idle();
        const int seeks=music::seeks;
        point(80,241);point(120,242);point(340,243);idle();
        assert(music::lastSeek==750 && music::seeks==seeks+1);
        point(340,241);point(298,241);point(140,240);idle();
        assert(music::lastSeek==250 && music::seeks==seeks+2);
        point(240,241);point(240,241);idle();
        assert(music::lastSeek==500 && music::seeks==seeks+3);
        point(124,423);idle();assert(music::test.volume==12);
        point(422,46);idle();assert(!visible()&&music::starts==starts);
        const int before=taps,network=provision::toggles;
        point(198,44);point(200,256);idle();assert(visible());
        point(370,247);point(371,56);held(Page::Settings,289,true);idle();
        assert(visible());
        point(370,247);point(371,55);held(Page::Settings,288,true);
        point(372,28);point(372,190);held(Page::Settings,423,true);
        point(371,55);idle(); // release exactly at threshold after reversal
        assert(!visible()&&network==provision::toggles&&canPreview());
        const int commands=music::commands;
        for(auto state:{music::State::Playing,music::State::Paused,music::State::Ready}){
            music::test.state=state;
            point(238,453);point(244,228);idle(30);assert(visible());
            point(240,331);point(238,405);held(Page::Music,406,true);
            point(244,473);point(244,303);idle();
            assert(visible() && music::commands==commands && before==taps);
            point(240,331);point(244,473);held(Page::Music,338,true);idle();
            assert(!visible()&&before==taps&&music::test.volume==12);
            assert(music::commands==commands && music::test.state==state);
            point(238,453);point(244,228);idle(30);assert(visible());
            point(422,46);idle();assert(!visible());
            assert(music::commands==commands && music::test.state==state);
        }
    }
    std::puts("four orientations: CST9220, four opening swipes, both vertical returns, brightness, tap/drag seek, volume, close and no accidental start OK");
}
void verticalReturns(){
    const int before=taps,net=provision::toggles,play=music::starts,stopped=music::stops;
    const int bright=brightness(128);
    swipe();
    tick(240,250);tick(240,350);idle();assert(visible()); // wrong direction
    tick(240,250);tick(290,162);idle();assert(visible()); // diagonal
    tick(320,246);tick(320,110,true);tick(320,90);idle();assert(visible());
    tick(240,303);for(int i=0;i<145;++i)tick(240,298);
    tick(240,88);idle();assert(visible()); // stationary long press is not a swipe
    tick(145,166);tick(145,124);tick(145,11);idle();
    assert(visible()&&brightness(128)==bright);
    tick(145,166);tick(145,124);tick(145,10);held(Page::Settings,324,true);idle();
    assert(!visible()&&brightness(128)==bright);
    swipe();
    tick(145,166);tick(251,166);tick(155,5);idle();
    assert(visible()&&brightness(128)!=bright); // a committed drag retains control
    tick(202,405);tick(206,313);
    for(int i=0;i<150;++i)tick(206,313);
    held(Page::Settings,388,true);
    tick(206,199);idle();assert(!visible());
    auto player=[](){tick(233,425);tick(229,215);idle(30);assert(visible());};
    player();
    tick(225,330);tick(225,218);idle();assert(visible());
    tick(225,330);tick(277,420);idle();assert(visible());
    tick(233,330);tick(233,356,true);tick(233,438);idle();assert(visible());
    tick(270,396);tick(268,472);idle();
    assert(!visible()&&music::test.volume==12&&music::stops==stopped);
    player();
    tick(164,396);tick(208,397);tick(171,472);idle();
    assert(visible()&&music::test.volume!=12);
    music::test.state=music::State::Playing;tick();
    tick(238,114);tick(239,203);tick(239,326);idle();
    assert(!visible()&&music::stops==stopped&&music::test.state==music::State::Playing);
    assert(play==music::starts&&net==provision::toggles&&taps==before);
    std::puts("vertical returns: direction, long hold, edge release, multitouch, slider capture, continued playback and no accidental actions OK");
}
void edgeReturns(){
    const int before=taps,changes=gallery::changes,requests=gallery::requests;
    // A short edge finish applies only when there is less than 192 px of
    // available travel. Reverse this same test on each horizontal menu.
    for(bool left:{true,false}){
        auto gesture=[&](int a,int b){
            int x=left?a:479-a;
            int end=left?b:479-b;
            tick(x,240);tick(end,240);idle();
        };
        const Page want=left?Page::Demo:Page::Mountains;
        gesture(50,242);assert(page()==want);
        gesture(192,1);assert(page()==want);   // 191 of 192 available
        gesture(56,9);assert(page()==want);    // 47 px is too short
        gesture(149,11);assert(page()==want);  // not quite at the edge
        gesture(58,10);assert(!visible());     // 48 px reaching the edge
    }
    assert(taps==before && changes==gallery::changes && requests==gallery::requests);
    std::puts("horizontal edge returns: limited travel, exact thresholds and no unintended changes OK");
}
void movingControls(){
    // A tap begun during settling is still suppressed if the renderer
    // finishes the transition before the contact is released.
    auto interruptedTap=[](int x,int y){
        blockActions(true);tick(x,y);
        blockActions(false);tick(x,y);idle(30);
    };
    const int net=provision::toggles,cmds=music::commands,changes=gallery::changes;
    const int requests=gallery::requests,before=taps;
    swipe();interruptedTap(339,246);
    assert(page()==Page::Settings && provision::toggles==net);tap(422,46);
    tick(240,440);tick(240,210);idle(30);interruptedTap(240,331);
    assert(page()==Page::Music && music::commands==cmds);tap(422,46);
    tick(110,200);tick(380,200);idle();interruptedTap(300,340);
    assert(page()==Page::Demo && gallery::changes==changes);tap(422,46);
    tick(380,200);tick(110,200);idle();interruptedTap(180,126);
    assert(page()==Page::Mountains && gallery::requests==requests);tap(422,46);
    interruptedTap(161,225);
    assert(!visible() && taps==before && canPreview());
    std::puts("settling guard: Wi-Fi, player, demo, gallery and clock taps stay suppressed until release OK");
}
void reversibleWeather(){
    using snow::Touch;
    constexpr unsigned span=Touch::transition;
    for(unsigned t:{0u,9092u,0xffffff6au}){
        Touch a;
        a.toggle(t);
        assert(a.showing(t)&&a.alpha(t)==0);
        assert(a.alpha(t+span)==255&&a.alpha(t+span+500)==255);
        auto end=t+Touch::lifetime;
        assert(a.alpha(end-Touch::timeoutFade)==255&&a.alpha(end)==0);
        int last=255;
        for(unsigned ms=0;ms<=Touch::timeoutFade;ms++){
            auto time=end-Touch::timeoutFade+ms;
            int now=a.alpha(time);
            assert(now<=last&&now>=0);
            last=now;
            auto b=a;
            b.toggle(time);
            assert(b.showing(time)&&b.alpha(time)==now&&b.alpha(time+span)==255);
        }
        for(unsigned dt=0;dt<=span;++dt){
            auto b=a;
            b.toggle(t+dt);
            assert(!b.showing(t+dt));
            assert(b.alpha(t+dt)==a.alpha(t+dt));
            for(unsigned j=0;j<=dt;j++)
                assert(b.alpha(t+dt+j)==a.alpha(t+dt-j));
            auto time=t+dt+dt/2;
            int before=b.alpha(time);
            b.toggle(time);
            assert(b.showing(time)&&b.alpha(time)==before&&b.alpha(time+span)==255);
        }
        a.settle(end);
        assert(!a.showing(end)&&!a.alpha(t+span));
        a.toggle(t);a.toggle(t+1200);
        last=255;
        for(unsigned ms=0;ms<=span;ms++){
            int alpha=a.alpha(t+1200+ms);
            assert(alpha<=last&&alpha>=0);last=alpha;
        }
        assert(last==0);
    }
    // Every partial gear frame must be a single cross-fade, including
    // the dark centre over the white disc. Protect both strip sentinels.
    assert(!visible());
    for(int x=380;x<449;x+=20){
        std::vector<P> raw(480*20+2);
        for(unsigned i=0;i<raw.size();i++)raw[i]=P(i*13577+123);
        auto solid=raw;
        paint(solid.data()+1,x,20);
        for(int alpha=0;alpha<=255;++alpha){
            auto v=raw;
            paint(v.data()+1,x,20,alpha);
            unsigned a=(alpha*32+127)/255;
            for(unsigned i=0;i<v.size();i++){
                unsigned base=raw[i],top=solid[i],expected=0;
                for(unsigned shift:{0u,5u,11u}){
                    unsigned mask=shift==5?63:31;
                    unsigned c=((base>>shift)&mask)*(32-a)+((top>>shift)&mask)*a;
                    expected|=(c>>5)<<shift;
                }
                assert(v[i]==expected);
            }
        }
    }
    puts("weather: manual and auto fade, reversals, timeout, tick wrap, all 256 gear levels and strip guards OK");
}
int main(){
    init(true);
    reversibleWeather();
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
    tap(422,46);playerTest();sideMenus();pendingPlayerKeys();seekTests();playlistTest();rotatedGestures();verticalReturns();edgeReturns();
    movingControls();
    std::puts("settings: display, debounce, multitouch, tap/center/swipe/double, slider, delayed NVS, toggle, failure, 20-column bounds passed");
}
