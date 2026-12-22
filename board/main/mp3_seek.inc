// Inside Decoder. Cache one file offset per 128 Layer III frames while
// seeking. A long forward jump scans headers once up to the target, not
// two complete passes over the TF file. The buffer is the old PCM block.
uint32_t mp3Offsets[512];
unsigned mp3Entries;
static unsigned kbps(const uint8_t* h){
    constexpr unsigned high[]={0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0};
    constexpr unsigned low[]={0,8,16,24,32,40,48,56,64,80,96,112,128,144,160,0};
    return ((h[1]&24)==24?high:low)[h[2]>>4];
}
bool seekMP3(uint64_t target){
    if(!target)return drmp3_seek_to_pcm_frame(&mp3,0);
    // Unusual streams retain the library's seek implementation.
    auto linear=[&](){
        return !seekCancelled() && drmp3_seek_to_pcm_frame(&mp3,0) &&
               drmp3_seek_to_pcm_frame(&mp3,target);
    };
    if(!mp3.onRead || !mp3.onSeek || mp3.streamLength>INT32_MAX ||
       mp3.streamStartOffset>=mp3.streamLength)return linear();
    constexpr unsigned stride=128,lead=16;
    const unsigned samples=rate>=32000?1152:576;
    const uint64_t raw=target+mp3.delayInPCMFrames;
    if(raw/samples<=lead)return linear();
    const uint64_t start=raw/samples-lead;
    if(!mp3Entries){
        mp3Offsets[0]=uint32_t(mp3.streamStartOffset);
        mp3Entries=1;
    }
    const auto slot=unsigned(std::min<uint64_t>(start/stride,mp3Entries-1));
    uint64_t pos=mp3Offsets[slot];
    if(!mp3.onSeek(mp3.pUserData,int(pos),DRMP3_SEEK_SET))return false;
    auto* data=reinterpret_cast<uint8_t*>(pcm);
    uint64_t base=pos,end=pos;
    for(uint64_t i=slot*stride;i<start;++i){
        if(pos+4>end){
            if(seekCancelled() || pos+4>mp3.streamLength)return false;
            unsigned keep=pos<end?unsigned(end-pos):0;
            if(keep)memmove(data,data+size_t(pos-base),keep);
            base=end-keep;
            end+=mp3.onRead(mp3.pUserData,data+keep,sizeof(pcm)-keep);
            if(pos+4>end)return false;
        }
        const uint8_t* h=data+size_t(pos-base);
        const unsigned br=kbps(h);
        const unsigned version=(h[1]>>3)&3, freq=(h[2]>>2)&3;
        constexpr unsigned rates[]={44100,48000,32000};
        if(h[0]!=255 || (h[1]&0xe6)!=0xe2 || !br || version==1 || freq==3 ||
           (rates[freq]>>(version==3?0:version==2?1:2))!=rate)return linear();
        pos+=samples*br*125/rate+((h[2]>>1)&1);
        if(pos>=mp3.streamLength)return false;
        if(i+1==uint64_t(mp3Entries)*stride && mp3Entries<512)
            mp3Offsets[mp3Entries++]=uint32_t(pos);
    }
    if(seekCancelled())return false;
    // Let dr_mp3 rebuild the bit reservoir and skip to the exact sample.
    drmp3_seek_point point{};
    point.seekPosInBytes=pos;
    point.pcmFrameIndex=raw;
    point.mp3FramesToDiscard=lead;
    point.pcmFramesToDiscard=uint16_t(raw%samples);
    if(!drmp3_bind_seek_table(&mp3,1,&point))return false;
    const bool ok=drmp3_seek_to_pcm_frame(&mp3,target);
    drmp3_bind_seek_table(&mp3,0,nullptr);
    return ok;
}
