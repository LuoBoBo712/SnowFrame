// Read-only USB query. Called on the music worker only, never on the GUI task.
std::atomic<uint32_t> queryHash{0};
std::atomic<bool> queryPending{false};
struct TitleQuery {
    uint32_t wanted;
    int64_t deadline;
    int files,hits,errors,entries;
    bool partial,interrupted;
    char path[sizeof(Track::path)],candidate[sizeof(Track::path)];
    uint8_t buf[1536],text[2304];
    m4a::Reader reader;
    bool cancel(){
        if(terminate.load() || uxQueueMessagesWaiting(q) || queryPending.load())interrupted=true;
        if(esp_timer_get_time()>deadline)partial=true;
        return interrupted||partial;
    }
    bool match(const uint8_t* data,size_t n)const{
        for(size_t i=0;i+9<=n;i++){
            if((data[i]&192)==128)continue;
            uint32_t h=2166136261u;
            for(unsigned j=0;j<9;j++)h=(h^data[i+j])*16777619u;
            if(h==wanted)return true;
        }
        return false;
    }
    static uint32_t be(const uint8_t* a){return (uint32_t(a[0])<<24)|(uint32_t(a[1])<<16)|(a[2]<<8)|a[3];}
    static uint32_t le(const uint8_t* a){return __builtin_bswap32(be(a));}
    static uint32_t syncSize(const uint8_t* a){
        if(be(a)&0x80808080u)return 0;
        return (a[0]<<21)|(a[1]<<14)|(a[2]<<7)|a[3];
    }
    static bool take(FILE* f,uint64_t p,uint64_t end,uint8_t* b,size_t n){
        return p<=end&&n<=end-p&&p<=0x7fffffffu&&!fseek(f,long(p),SEEK_SET)&&fread(b,1,n,f)==n;
    }
    bool title(FILE* f,uint64_t pos,uint64_t end,unsigned encoding){
        if(pos>=end)return false;
        size_t n=std::min<uint64_t>(end-pos,sizeof buf);
        if(!take(f,pos,end,buf,n))return false;
        if(encoding!=1 && encoding!=2)return match(buf,n);
        bool little=n>=2&&buf[0]==0xff&&buf[1]==0xfe;
        size_t k=0;
        for(size_t i=0;i+1<n;i+=2){
            unsigned v=little?buf[i]+256u*buf[i+1]:256u*buf[i]+buf[i+1];
            if(v==0xfeff)continue;
            if(v<128)text[k++]=v;
            else{
                if(v<2048)text[k++]=192|(v>>6);
                else{text[k++]=224|(v>>12);text[k++]=128|((v>>6)&63);}
                text[k++]=128|(v&63);
            }
        }
        return match(text,k);
    }
    bool atoms(FILE* f,uint64_t p,uint64_t end,int depth,int& budget){
        uint8_t b[16];
        while(p<end && budget-->0 && !cancel()){
            if(!take(f,p,end,b,8))return false;
            uint64_t n=be(b),header=8;
            auto type=be(b+4);
            if(n==1){
                if(!take(f,p+8,end,b,8))return false;
                n=(uint64_t(be(b))<<32)|be(b+4);header=16;
            }else if(!n)n=end-p;
            if(n<header||n>end-p)return false;
            auto lo=p+header,hi=p+n;
            if(type==0x64617461 && depth==5){ // data under ilst / copyright-nam
                if(take(f,lo,hi,b,8)&&title(f,lo+8,hi,b[3]==2?2:3))return true;
            }else if((type==0x6d6f6f76&&depth==0) || (type==0x75647461&&depth==1) ||
                     (type==0x6d657461&&(depth==1||depth==2)) ||
                     (type==0x696c7374&&depth==3) || (type==0xa96e616d&&depth==4)){
                bool meta=type==0x6d657461;
                if(atoms(f,lo+(meta?4:0),hi,meta?3:depth+1,budget))return true;
            }
            p=hi;
        }
        return false;
    }
    bool id3(FILE* f,uint64_t end){
        uint8_t b[10];
        if(!take(f,0,end,b,10)||memcmp(b,"ID3",3)||b[3]<2||b[3]>4)return false;
        int ver=b[3],head=ver==2?6:10;
        uint64_t p=10;
        end=std::min<uint64_t>(end,10+syncSize(b+6));
        if((b[5]&64)&&ver>=3){
            if(!take(f,p,end,b,4))return false;
            p+=ver==4?syncSize(b):uint64_t(4)+be(b);
        }
        for(int i=0;i<128 && p<end && !cancel();i++){
            if(!take(f,p,end,b,head)||!b[0])return false;
            uint32_t n=ver==2?be(b+2)&0xffffff:ver==4?syncSize(b+4):be(b+4);
            p+=head;
            if(!n||p>end||n>end-p)return false;
            if((ver==2?!memcmp(b,"TT2",3):!memcmp(b,"TIT2",4))&&take(f,p,end,b,1))
                return title(f,p+1,p+n,b[0]);
            p+=n;
        }
        return false;
    }
    bool flac(FILE* f,uint64_t end){
        uint8_t b[6];
        if(!take(f,0,end,b,4)||memcmp(b,"fLaC",4))return false;
        uint64_t p=4;
        for(int i=0;i<64&&!cancel();i++){
            if(!take(f,p,end,b,4))return false;
            auto type=b[0];
            uint64_t stop=p+4+(be(b)&0xffffff);
            if(stop>end)return false;
            p+=4;
            if((type&127)==4){
                if(!take(f,p,stop,b,4))return false;
                p+=4ull+le(b);
                if(!take(f,p,stop,b,4))return false;
                unsigned count=le(b);p+=4;
                for(unsigned j=0;j<count&&j<128&&!cancel();j++){
                    if(!take(f,p,stop,b,4))return false;
                    uint32_t n=le(b);p+=4;
                    if(p+n>stop)return false;
                    if(n>6&&take(f,p,stop,b,6)&&!strncasecmp((char*)b,"TITLE=",6)&&title(f,p+6,p+n,3))return true;
                    p+=n;
                }
            }
            if(type&128)return false;
            p=stop;
        }
        return false;
    }
    void inspect(const char* name){
        Kind k=kind(name);
        if(k==Kind::None)return;
        ++files;
        bool byName=match((const uint8_t*)name,strlen(name)),byTitle=false;
        int vivid=0;
        FILE* f=fopen(path,"rb");
        if(!f){++errors;if(k==Kind::M4a)vivid=-1;}
        else{
            if(!byName&&!fseek(f,0,SEEK_END)){
                long n=ftell(f);
                int budget=256;
                if(n>0)byTitle=k==Kind::M4a?atoms(f,0,n,0,budget):k==Kind::Flac?flac(f,n):id3(f,n);
            }
            if(k==Kind::M4a&&(byTitle||byName)){
                bool ok=reader.open(f);
                vivid=reader.objectType==0x101?1:ok?0:-1;
                reader.close();
            }
            fclose(f);
        }
        if(!byName&&!byTitle)return;
        ++hits;
        bool listed=false;
        for(int i=0;i<state.count;i++)if(!strcmp(path,tracks[i].path)){listed=true;break;}
        if(listed&&vivid!=1&&!candidate[0])strcpy(candidate,path);
        if(hits<=8)ESP_LOGI(tag,"TF lookup hit via=%s format=%s AV3A=%d listed=%d",
            byName?"name":"title",k==Kind::M4a?"M4A":k==Kind::Mp3?"MP3":k==Kind::Flac?"FLAC":k==Kind::Wav?"WAV":"AAC",
            vivid,int(listed));
    }
    void walk(int depth){
        size_t prefix=strlen(path);
        DIR* dir=opendir(path);
        if(!dir){++errors;return;}
        while(!cancel()){
            auto* e=readdir(dir);
            if(!e)break;
            if(++entries>768||files>=192){partial=true;break;}
            if(e->d_name[0]=='.'||!strcasecmp(e->d_name,"System Volume Information")||!strcasecmp(e->d_name,"$RECYCLE.BIN"))continue;
            int n=snprintf(path+prefix,sizeof(path)-prefix,"/%s",e->d_name);
            if(n<0||size_t(n)>=sizeof(path)-prefix)++errors;
            else if(e->d_type==DT_DIR){if(depth<3)walk(depth+1);}
            else inspect(e->d_name);
            path[prefix]=0;
        }
        closedir(dir);
    }
};
void runLookup(){
    if(!card){ESP_LOGI(tag,"TF lookup unavailable no_card");return;}
    auto* s=static_cast<TitleQuery*>(heap_caps_calloc(1,sizeof(TitleQuery),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!s){ESP_LOGI(tag,"TF lookup unavailable memory");return;}
    s->wanted=queryHash.load();s->deadline=esp_timer_get_time()+4000000;
    strcpy(s->path,root);
    s->walk(0);
    if(s->candidate[0]&&!s->cancel()&&decoder->format==Kind::None){
        bool ok=decoder->open(s->candidate);
        unsigned frames=ok?decoder->read():0;
        decoder->close();
        memset(decoder->pcm,0,sizeof decoder->pcm);
        ESP_LOGI(tag,"TF lookup decode_frames=%u output=off",frames);
    }
    ESP_LOGI(tag,"TF lookup done hits=%d files=%d errors=%d partial=%d interrupted=%d output=off",
        s->hits,s->files,s->errors,int(s->partial),int(s->interrupted));
    heap_caps_free(s);
}
