// Native framebuffer replay, with mock sensors, offline weather and sound disabled.
#include "frame.h"
#include "panel.h"
#include "settings.h"
#include "menu_slide.h"
#include "settings_host.h"
#include "gallery_host.h"
#include "meili_meta.h"
#include "music.h"
#include <cmath>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif
namespace music {
unsigned seeks=0,steps=0;
int current=0;
bool entry(int index,unsigned revision,Entry& song){
    assert(revision==1 && index>=0 && index<8);
    const char* titles[]={"山野之歌","风吹雪峰","月光下的山谷","晨雾 · 明永冰川","星河与远山",
                          "星空之下","雪峰上的月光","最后的光"};
    const char* codecs[]={"FLAC","MP3","WAV","M4A","AAC"};
    std::strcpy(song.title,titles[index]);
    std::strcpy(song.format,codecs[index%5]);
    return true;
}
void select(int index,unsigned revision){
    assert(index==5 && revision==1 && current==0);
    current=index;
}
Status status(){
    Status mock{};
    mock.state=State::Ready;mock.count=8;mock.index=current;mock.duration=243;
    mock.revision=1;mock.mode=Mode(steps);
    Entry song{};entry(current,1,song);
    std::strcpy(mock.title,song.title);std::strcpy(mock.format,song.format);
    mock.elapsed=seeks && !current?182:0;mock.seekSerial=seeks;
    return mock;
}
void post(Command c,int v){
    if(c==Command::SetMode){
        ++steps;
        assert(steps<=3 && v==int(steps));
        return;
    }
    assert(c==Command::Seek && v==750 && seeks==0);
    ++seeks;
}
}
using namespace snow;
alignas(16) static unsigned char peak[meiliSize];
alignas(16) static Pixel tile[Height*20],screen[Width*Height],cache[Width*Height],packed[Width*Height];
static Touch overlay;
static void feed(unsigned ms){
    int x=-1,y=-1;
    if((ms>=300&&ms<=350)||(ms>=2150&&ms<=2200))x=y=236;
    auto vertical=[&](unsigned start,int first,int last){
        if(ms>=start && ms<=start+300){
            x=222;
            y=first+(last-first)*int(ms-start)/300;
        }
    };
    vertical(1150,20,126); // cancel a partial pull over a live clock
    vertical(3000,22,292);
    // Try to pull the settings page away, then change direction and
    // release below threshold without leaving the settings page.
    if(ms>=3850 && ms<=4220){
        x=207;
        y=ms<4010?390-int(ms-3850)*3/2:
          ms<4100?150:150+int(ms-4100);
    }
    vertical(4700,356,86);
    vertical(5300,450,180);
    if(ms>=5890 && ms<=6490){
        x=40+int(ms-5890)/2;y=241;
    }
    auto tap=[&](unsigned start,int a,int b){
        if(ms>=start && ms<=start+40){ x=a; y=b; }
    };
    tap(6890,380,109);
    tap(7520,301,46);
    if(ms>=8330 && ms<=8430){x=325-2*int(ms-8330);y=264;}
    tap(9100,162,111);
    tap(9660,380,109);
    tap(10200,380,109);
    vertical(11050,183,453);
    auto horizontal=[&](unsigned start,int first,int last){
        if(ms>=start && ms<=start+300){
            x=first+(last-first)*int(ms-start)/300;
            y=217;
        }
    };
    horizontal(11800,375,105); // select a scene
    horizontal(13100,105,375); // return without changing the scene
    horizontal(13800,105,375); // light demo
    horizontal(15100,375,105); // return without switching the demo on
    nowUs=ms*1000LL;
    overlay.settle(ms);
    prefs::clockShown(overlay.showing(ms)&&overlay.alpha(ms)>0);
    prefs::sample(ms,true,x>=0,false,x,y);
    if(prefs::action()==prefs::Action::Open)overlay={};
    if(prefs::action()==prefs::Action::Tap)overlay.toggle(ms);
    prefs::service();
}
int main(){
#ifdef _WIN32
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    auto* f=fopen("board/main/MEILI30.BIN","rb");
    assert(f&&fread(peak,1,sizeof peak,f)==sizeof peak);
    fclose(f);
    assert(selectMeili(peak));
    prefs::init(true);
    gallery::fake.meili=true;
    gallery::fake.namchaCard=gallery::Card::Missing;
    Weather w{};
    w.feed=Feed::Demo;w.temp=9;w.humidity=68;w.wind10=24;w.dir=0;w.icon=1;
    Panel info{20802,7*3600+59*60,Sync::Local,w,83,true};
    unsigned next=0;
    int up=0,down=0,last=0;
    using Page=prefs::Page;
    struct Visit {
        Page page;
        const char* name;
        unsigned open,close;
        int incoming=0,outgoing=0;
    } visits[]={
        {Page::Settings,"settings",3000,4700},
        {Page::Music,"music",5300,11050},
        {Page::Mountains,"mountains",11800,13100},
        {Page::Demo,"demo",13800,15100}
    };
    slide::Motion motion;
    Page cached=Page::None;
    int previous=0;
    for(unsigned i=0;i<480;i++){
        unsigned ms=i*1000/30;
        for(;next<=ms;next+=10)feed(next);
        int a=overlay.alpha(ms);
        if(a>0&&a<255){up+=a>last;down+=a<last;}
        last=a;
        const Page logical=prefs::page();
        assert((logical!=Page::None)==prefs::visible());
        const auto drag=prefs::drag();
        const auto state=motion.update(logical,int64_t(ms)*1000,drag);
        if(drag.page!=Page::None)assert(state.shown==drag.shown && state.page==drag.page);
        prefs::blockActions(state.active());
        Visit* active=nullptr;
        for(auto& visit:visits)if(ms>=visit.open && ms<visit.close+580)active=&visit;
        const bool opening=active && ms<active->close;
        const bool committed=active && ms>=active->open+350 && ms<active->close+350;
        assert(logical==(committed?active->page:Page::None));
        const bool reverse=ms>=3850 && ms<4520;
        if(ms>=4020 && ms<=4100)assert(state.shown==240);
        if(ms>=4470 && ms<=4700)assert(state.shown==480);
        assert(int(state.shown)>=0 && int(state.shown)<=480);
        if(ms>=1150 && ms<1840){
            assert(logical==Page::None && a==255);
            if(ms>=1460 && ms<=1490)assert(state.shown==106);
            if(ms>=1690)assert(!state.active() && !state.shown);
        }else if(state.active()){
            assert(active && state.page==active->page && !a);
            if(!reverse)assert(opening ? state.shown>=previous : state.shown<=previous);
            if(!reverse && state.shown>0 && state.shown<480 && state.shown!=previous){
                if(opening)++active->incoming;
                else ++active->outgoing;
            }
        }else assert(state.shown==(committed?480:0));
        previous=state.shown;
        if(state.page!=Page::None && (cached!=state.page || !state.active())){
            // Keep the last complete menu for reverse motion, even once
            // the logical page and live menu controls have gone away.
            prefs::paint(cache,0,480,255,state.page);
            if(!state.horizontal()){
                for(int x=0;x<Width;x+=20){
                    prefs::paint(packed+x*Height,x,20,255,state.page);
                    for(int y=0;y<Height;++y)assert(!std::memcmp(cache+y*Width+x,packed+x*Height+y*20,40));
                }
            }
            cached=state.page;
        }
        if(state.shown>0)assert(cached==state.page);
        assert(!provision::toggles && !gallery::changes && !gallery::requests);
        if(ms>=750 && ms<2200)assert(a==255);
        if(ms>=2600)assert(!a);
        float t=float(ms)*.00078539816f;
        View pose{.21f*std::sin(t),.09f*std::sin(t*2)};
        float wind=std::sin(float(ms)*.00009817477f);
        const bool mountain=state.shown<480;
        if(mountain){
            prepareLight(info.day,info.second);
            prepareView(pose,wind);
            if(a)preparePanel(info);
        }
        prefs::brightness(state.shown?166:140+(26*a+127)/255);
        for(int x=0;x<Width;x+=20){
            if(mountain){
                const bool footer=!a && state.page==Page::Music && state.shown>=Height-weatherFooter;
                assert(renderColumns(tile,x,20,pose,wind,true,info.second,info.day,nullptr,footer||a==255,true));
                if(footer){
                    Pixel reference[Height*20];
                    assert(renderColumns(reference,x,20,pose,wind,true,info.second,info.day,nullptr,false,true));
                    assert(!std::memcmp(tile,reference,weatherFooter*20*sizeof(Pixel)));
                }
                if(a)paintPanel(tile,x,20,info,a);
                if(a && x<449 && x+20>393)prefs::paint(tile,x,20,a);
                if(state.active())slide::blend(tile,x,20,state.horizontal()?cache:packed,state,true);
            }else{
                slide::blend(tile,x,20,state.horizontal()?cache:packed,state,true);
            }
            for(int y=0;y<Height;y++)std::memcpy(screen+y*Width+x,tile+y*20,40);
        }
        // Verify the visible rectangle against the original full menu.
        // Each direction independently specifies which source edge enters
        // first. This covers partial tile widths as well as complete strips.
        if(state.active() && state.shown>0){
            const int left=Width-state.shown;
            const int dx=state.page==Page::Mountains?left:state.page==Page::Demo?-left:0;
            const int dy=state.page==Page::Music?left:state.page==Page::Settings?-left:0;
            const int w=Width-std::abs(dx);
            for(int y=0;y<Height-std::abs(dy);++y){
                const auto* dst=screen+(y+(dy>0?dy:0))*Width+(dx>0?dx:0);
                const auto* src=cache+(y+(dy<0?-dy:0))*Width+(dx<0?-dx:0);
                assert(!std::memcmp(dst,src,w*sizeof(Pixel)));
            }
        }
        assert(fwrite(screen,1,sizeof screen,stdout)==sizeof screen);
    }
    assert(!prefs::visible()&&up>=5&&down>=5&&music::seeks==1);
    assert(music::current==5 && music::steps==3);
    for(const auto& v:visits){
        fprintf(stderr,"Page %s: %d distinct intermediate frames in, %d out.\n",v.name,v.incoming,v.outgoing);
        assert(v.incoming>=11 && v.outgoing>=11);
    }
    assert(!previous);
    fprintf(stderr,"UI replay passed, %d clock opening steps, %d clock closing steps, four pixel-exact drag pairs, midway hold and reversal, clock pull-back, clipped music background, one seek, playlist page and select, three modes, no play or pairing.\n",up,down);
}
