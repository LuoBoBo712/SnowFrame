    // Reuse packet for two bounded ADTS header searches. An unindexed
    // stream has only an estimated duration, so VBR seeks are approximate.
    long adtsStart,adtsEnd;
    unsigned packetSize(const uint8_t* h)const{
        constexpr unsigned hz[]={96000,88200,64000,48000,44100,32000,24000,22050,
                                  16000,12000,11025,8000,7350,0,0,0};
        if(h[0]!=0xff || (h[1]&0xf6)!=0xf0 || (h[6]&3) ||
           hz[(h[2]>>2)&15]!=sampleRate || (((h[2]&1u)<<2)|(h[3]>>6))!=channelCount)return 0;
        const unsigned bytes=((h[3]&3)<<11)|(h[4]<<3)|(h[5]>>5);
        return bytes>((h[1]&1)?7u:9u)?bytes:0;
    }
    long findAdts(long at,bool previous){
        if(at<adtsStart || at>=adtsEnd || seekCancelled())return -1;
        // The 13-bit length includes the ADTS header.
        const long first=std::max(adtsStart,at-8190);
        const size_t n=size_t(std::min(at-first+7,adtsEnd-first));
        if(n<7 || fseek(file,first,SEEK_SET) || fread(packet,1,n,file)!=n)return -1;
        unsigned probes=0;
        for(long i=long(n)-7;i>=0;--i){
            const unsigned bytes=packetSize(packet+i);
            if(!bytes || long(bytes)>adtsEnd-first-i)continue;
            const long next=first+i+long(bytes);
            if(next<=at)continue;
            if(previous){
                if(next==at+1)return first+i;
                continue;
            }
            if(next==adtsEnd)return first+i;
            // Require a second consistent frame to reject payload sync bits.
            if(adtsEnd-next<7)continue;
            if(++probes>8 || seekCancelled())return -1;
            uint8_t h[7];
            if(fseek(file,next,SEEK_SET) || fread(h,1,7,file)!=7)return -1;
            const unsigned second=packetSize(h);
            if(second && long(second)<=adtsEnd-next)return first+i;
        }
        return -1;
    }
    bool seek(uint64_t& target,int16_t* pcm){
        if(!file || !handle || !pcm || target>=frames || seekCancelled())return false;
        const uint64_t au=target/1024;
        bool prime=au!=0;
        if(container){
            if(!mp4.seek(uint32_t(au-prime),seekCancelled))return false;
        }else{
            if(adtsStart<0 || adtsEnd<=adtsStart)return false;
            const long offset=long(au*uint64_t(adtsEnd-adtsStart)/((frames+1023)/1024));
            long start=findAdts(adtsStart+offset,false);
            if(start<0)return false;
            prime=start>adtsStart;
            if(prime)start=findAdts(start-1,true);
            if(start<0 || fseek(file,start,SEEK_SET))return false;
        }
        // Reset cached decoder state and warm up the overlap window in the
        // caller's PCM buffer. No pre-roll samples reach the speaker.
        if(seekCancelled() || esp_aac_dec_reset(handle)!=ESP_AUDIO_ERR_OK)return false;
        if(prime && read(pcm,2048*2*sizeof(int16_t))!=1024)return false;
        if(seekCancelled())return false;
        target=au*1024;
        return true;
    }
