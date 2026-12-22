#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <vector>
#include "music.h"
#include "dr_libs/dr_mp3.h"
#include "dr_libs/dr_wav.h"
#include "dr_libs/dr_flac.h"

namespace {
using music::maxTracks;
#include "format.inc"
bool cancelled=false;
bool seekCancelled(){return cancelled;}
// AAC uses its own hardware-specific decoder, outside this test.
struct Aac {
    unsigned sampleRate,channelCount;
    uint64_t frames;
    void close(){std::abort();}
    bool open(const char*){std::abort();}
    unsigned read(int16_t*,size_t){std::abort();}
    bool seek(uint64_t&,int16_t*){std::abort();}
};
#include "reader.inc"

void require(bool ok,const char* name,const char* context,uint64_t target=0){
    if(!ok){
        std::fprintf(stderr,"%s: %s (frame %llu)\n",name,context,(unsigned long long)target);
        std::exit(1);
    }
}
void verify(Decoder& decoder,const char* name){
    // A complete linear decode is the reference. In particular, a lossy MP3
    // must be compared against its own decoded PCM, not the original WAV.
    require(decoder.open(name),name,"can't open");
    const unsigned seconds=std::strcmp(name,"long-vbr.mp3")==0 ? 257 : 9;
    std::vector<int16_t> pcm;
    pcm.reserve(2*(seconds+1)*decoder.rate);
    for(unsigned n;(n=decoder.read());){
        require(n<=block && pcm.size()<2*(seconds+1)*decoder.rate,name,"invalid frame count");
        pcm.insert(pcm.end(),decoder.pcm,decoder.pcm+2*n);
    }
    const uint64_t frames=pcm.size()/2;
    require(frames>=seconds*decoder.rate && frames<(seconds+1)*decoder.rate,name,"invalid duration",frames);
    if(decoder.length)require(frames==decoder.length,name,"length disagrees with decode",frames);
    require(decoder.seconds()>0,name,"time rail unavailable");
    if(decoder.channels==1){
        for(size_t i=0;i<pcm.size();i+=2)require(pcm[i]==pcm[i+1],name,"mono to stereo");
    }
    decoder.close();
    require(decoder.open(name),name,"can't reopen");
    require(decoder.read()==block,name,"pre-seek block");
    cancelled=true;
    uint64_t aborted=frames/3;
    require(!decoder.seek(aborted),name,"cancelled seek unexpectedly succeeded");
    cancelled=false;
    const uint64_t requests[]={frames*3/4,frames/5,0,frames-1,frames/2+43,1,
                               block-1,block,block+1,frames-block-17,frames-37,0};
    unsigned jumps=0;
    for(uint64_t requested:requests){
        uint64_t target=requested;
        require(decoder.seek(target),name,"seek failed",requested);
        require(target==requested,name,"seek landing frame differs",requested);
        uint64_t cursor=target;
        for(int part=0;part<3;++part){
            unsigned n=decoder.read();
            require(n==std::min<uint64_t>(block,frames-cursor),name,"incorrect read size",cursor);
            if(!n)break;
            for(unsigned i=0;i<2*n;++i){
                if(decoder.pcm[i]!=pcm[2*cursor+i]){
                    std::fprintf(stderr,"seek to %llu: expected %d, got %d\n",
                        (unsigned long long)requested,int(pcm[2*cursor+i]),int(decoder.pcm[i]));
                    require(false,name,"PCM mismatch",cursor+i/2);
                }
            }
            cursor+=n;
        }
        ++jumps;
    }
    // Ensure that success on the long VBR fixture actually exercised the
    // index rather than falling back to a linear scan for every seek.
    if(seconds==257){
        require(decoder.mp3Entries>=70,name,"sparse MP3 index was not built");
        require(decoder.mp3.pSeekPoints==nullptr,name,"temporary MP3 point still bound");
        std::printf("PASS MP3 index: %u offsets, no temporary seek table retained\n",decoder.mp3Entries);
    }
    decoder.close();
    std::printf("PASS %s: %llu frames, %u seeks, PCM matches sequential decode\n",
                name,(unsigned long long)frames,jumps);
}
}
int main(int argc,char** argv){
    static Decoder decoder{};
    if(argc!=10)return 1;
    for(int i=1;i<argc;++i)verify(decoder,argv[i]);
}
