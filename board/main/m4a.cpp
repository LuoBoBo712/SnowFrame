#include "m4a.h"
#include <limits.h>
#include <string.h>

namespace m4a {
namespace {
using U=uint32_t;
using Byte=uint8_t;
struct Box {uint64_t start,end; U type;};
constexpr U tag(const char (&s)[5]){
    return U(s[0])<<24|U(s[1])<<16|U(s[2])<<8|U(s[3]);
}
U be32(const Byte* p){return U(p[0])<<24|U(p[1])<<16|U(p[2])<<8|p[3];}
uint64_t be64(const Byte* p){return (uint64_t(be32(p))<<32)|be32(p+4);}
bool fetch(FILE* f,uint64_t pos,uint64_t end,void* out,size_t n){
    if(pos>end || n>end-pos || pos>LONG_MAX)return false;
    if(ftell(f)!=long(pos) && fseek(f,long(pos),SEEK_SET)!=0)return false;
    return fread(out,1,n,f)==n;
}
// No recursion through arbitrary container data. Never advance past a parent.
bool next(FILE* f,uint64_t& pos,uint64_t end,Box& out){
    Byte b[8];
    if(!fetch(f,pos,end,b,8))return false;
    uint64_t len=be32(b);
    U type=be32(b+4),head=8;
    if(len==1){
        if(!fetch(f,pos+8,end,b,8))return false;
        len=be64(b);head=16;
    }else if(!len)len=end-pos;
    if(len<head || len>end-pos)return false;
    out={pos+head,pos+len,type};
    pos+=len;
    return true;
}
bool find(FILE* f,Box parent,U type,Box& out){
    uint64_t pos=parent.start;
    for(unsigned n=0;n<65536 && pos<parent.end;n++){
        Box b;
        if(!next(f,pos,parent.end,b))return false;
        if(b.type==type){out=b;return true;}
    }
    return false;
}
// Descriptors in esds use a one-byte tag followed by a 1..4 byte
// base-128 length. Both canonical and padded descriptor sizes are common.
bool descriptor(FILE* f,Box parent,Byte type,Box& out){
    uint64_t p=parent.start;
    for(unsigned n=0;n<32 && p<parent.end;n++){
        Byte id,b;
        if(!fetch(f,p++,parent.end,&id,1))return false;
        U len=0;
        for(int i=0;i<4;i++){
            if(!fetch(f,p++,parent.end,&b,1))return false;
            len=(len<<7)|(b&127);
            if(!(b&128))break;
        }
        if((b&128) || len>parent.end-p)return false;
        if(id==type){out={p,p+len,id};return true;}
        p+=len;
    }
    return false;
}
bool config(Reader& r,Box entry){
    FILE* f=r.source;
    Byte b[28];
    if(entry.type==tag("av3a")){r.objectType=0x101;return false;}
    if(entry.type!=tag("mp4a") || !fetch(f,entry.start,entry.end,b,28))return false;
    unsigned version=(b[8]<<8)|b[9];
    if(version>1)return false;
    entry.start+=28+(version==1?16:0);
    Box esds,wave,es,dc,asc;
    if(find(f,entry,tag("sinf"),wave))return false;
    if(!find(f,entry,tag("esds"),esds) &&
       !(find(f,entry,tag("wave"),wave) && find(f,wave,tag("esds"),esds)))return false;
    esds.start+=4;
    if(!descriptor(f,esds,3,es) || !fetch(f,es.start,es.end,b,3))return false;
    const Byte flags=b[2];
    es.start+=3;
    if(flags&128)es.start+=2;
    if(flags&64){
        if(!fetch(f,es.start,es.end,b,1))return false;
        es.start+=1+b[0];
    }
    if(flags&32)es.start+=2;
    if(!descriptor(f,es,4,dc) || !fetch(f,dc.start,dc.end,b,13))return false;
    if((b[0]!=0x40 && b[0]!=0x67) || (b[1]>>2)!=5)return false;
    dc.start+=13;
    if(!descriptor(f,dc,5,asc) || asc.end-asc.start<2 || asc.end-asc.start>sizeof r.asc)return false;
    r.ascSize=unsigned(asc.end-asc.start);
    if(!fetch(f,asc.start,asc.end,r.asc,r.ascSize))return false;
    // mp4a.channelcount often says 2 even for mono. The decoder's ASC wins.
    r.objectType=r.asc[0]>>3;
    if(r.objectType!=2)return false; // AAC-LC
    constexpr U rates[]={96000,88200,64000,48000,44100,32000,24000,22050,16000,12000,11025,8000,7350};
    unsigned freq=((r.asc[0]&7)<<1)|(r.asc[1]>>7);
    unsigned tail=1;
    if(freq==15){
        if(r.ascSize<5)return false;
        r.rate=(be32(r.asc+1)>>7)&0xffffff;
        tail=4;
    }else{
        if(freq>=sizeof rates/sizeof rates[0])return false;
        r.rate=rates[freq];
    }
    r.channels=(r.asc[tail]>>3)&15;
    return r.rate>0 && (r.channels==1 || r.channels==2) && !(r.asc[tail]&4);
}
bool table(FILE* f,Box b,unsigned skip,unsigned stride,Reader::Table& t){
    Byte data[4];
    if(!fetch(f,b.start+skip,b.end,data,4))return false;
    t={b.start+skip+4,be32(data),0,0};
    return t.count && (!stride || t.count<=(b.end-t.pos)/stride);
}
template<size_t N> const Byte* item(FILE* f,Reader::Table& t,U i,unsigned stride,Byte (&cache)[N]){
    if(i>=t.count)return nullptr;
    if(i<t.index || i-t.index>=t.loaded){
        U n=t.count-i;
        if(n>N/stride)n=N/stride;
        uint64_t pos=t.pos+uint64_t(i)*stride;
        if(!fetch(f,pos,t.pos+uint64_t(t.count)*stride,cache,n*stride))return nullptr;
        t.index=i;t.loaded=n;
    }
    return cache+(i-t.index)*stride;
}
bool selectTrack(Reader& r,Box trak){
    FILE* f=r.source;
    Box mdia,hdlr,minf,stbl,stsd,stsz,stsc,co;
    Byte b[4];
    if(!find(f,trak,tag("mdia"),mdia) || !find(f,mdia,tag("hdlr"),hdlr) ||
       !fetch(f,hdlr.start+8,hdlr.end,b,4) || be32(b)!=tag("soun") ||
       !find(f,mdia,tag("minf"),minf) || !find(f,minf,tag("stbl"),stbl) ||
       !find(f,stbl,tag("stsd"),stsd) || !find(f,stbl,tag("stsz"),stsz) ||
       !find(f,stbl,tag("stsc"),stsc))return false;
    if(find(f,stbl,tag("stco"),co))r.offsetWidth=4;
    else if(find(f,stbl,tag("co64"),co))r.offsetWidth=8;
    else return false;
    if(!fetch(f,stsz.start+4,stsz.end,b,4))return false;
    r.fixedSize=be32(b);
    if(!table(f,stsz,8,r.fixedSize?0:4,r.sizes) ||
       !table(f,co,4,r.offsetWidth,r.offsets) || !table(f,stsc,4,12,r.runs) ||
       r.runs.count>r.offsets.count || !fetch(f,stsd.start+4,stsd.end,b,4))return false;
    const Byte* first=item(f,r.runs,0,12,r.runBuffer);
    if(!first || be32(first)!=1 || !be32(first+4))return false;
    r.description=be32(first+8);
    if(!r.description || r.description>be32(b) || r.description>256)return false;
    uint64_t p=stsd.start+8;
    Box entry{};
    for(U i=0;i<r.description;i++)if(!next(f,p,stsd.end,entry))return false;
    if(!config(r,entry))return false;
    r.frames=uint64_t(r.sizes.count)*1024;
    r.nextChange=1;
    return true;
}
bool media(Reader& r,uint64_t pos){
    if(pos>=r.mediaStart && pos<r.mediaEnd)return true;
    uint64_t p=0;
    for(unsigned n=0;n<65536 && p<r.length;n++){
        Box box;
        if(!next(r.source,p,r.length,box))return false;
        if(box.type==tag("mdat") && pos>=box.start && pos<box.end){
            r.mediaStart=box.start;r.mediaEnd=box.end;
            return true;
        }
    }
    return false;
}
bool chunkRun(Reader& r){
    if(r.chunk>=r.offsets.count)return false;
    U number=r.chunk+1; // stsc is one-based
    if(number==r.nextChange){
        const Byte* cur=item(r.source,r.runs,r.run,12,r.runBuffer);
        if(!cur || be32(cur)!=number || be32(cur+8)!=r.description)return false;
        r.perChunk=be32(cur+4);
        ++r.run;
        r.nextChange=0;
        if(r.run<r.runs.count){
            const Byte* nextRun=item(r.source,r.runs,r.run,12,r.runBuffer);
            if(!nextRun)return false;
            r.nextChange=be32(nextRun);
            if(r.nextChange<=number || r.nextChange>r.offsets.count)return false;
        }
    }
    if(!r.perChunk || r.perChunk>r.sizes.count-r.sample)return false;
    return true;
}
bool nextChunk(Reader& r){
    if(!chunkRun(r))return false;
    const Byte* offset=item(r.source,r.offsets,r.chunk,r.offsetWidth,r.offsetBuffer);
    if(!offset)return false;
    r.cursor=r.offsetWidth==4?be32(offset):be64(offset);
    if(!media(r,r.cursor))return false;
    ++r.chunk;r.remaining=r.perChunk;
    return true;
}
}
void Reader::close(){memset(this,0,sizeof(*this));}
bool Reader::open(FILE* file){
    close();
    if(!file || fseek(file,0,SEEK_END)!=0)return false;
    long size=ftell(file);
    if(size<=0)return false;
    source=file;length=uint64_t(size);
    Box moov;
    if(find(file,{0,length,0},tag("moov"),moov)){
        uint64_t p=moov.start;
        for(unsigned n=0;n<65536 && p<moov.end;n++){
            Box track;
            if(!next(file,p,moov.end,track))break;
            if(track.type==tag("trak") && selectTrack(*this,track)){
                if(nextChunk(*this))return true;
                break;
            }
        }
    }
    // Preserve a diagnostic only. This is a different codec inside M4A.
    bool vivid=objectType==0x101;
    close();
    if(vivid)objectType=0x101;
    return false;
}
bool Reader::seek(U au,bool (*cancelled)()){
    if(!source || au>=sizes.count)return false;
    // Walk stsc runs, not packets. Only the selected chunk requires an
    // offset read and, for variable-size samples, a local prefix sum.
    sample=chunk=remaining=perChunk=run=0;
    nextChange=1;
    while(true){
        if((cancelled && cancelled()) || !chunkRun(*this))return false;
        const U chunks=(nextChange?nextChange-1:offsets.count)-chunk;
        if(!chunks || chunks>(sizes.count-sample)/perChunk)return false;
        const U skip=(au-sample)/perChunk;
        if(skip<chunks){
            chunk+=skip;sample+=skip*perChunk;
            break;
        }
        chunk+=chunks;sample+=chunks*perChunk;
    }
    if(!nextChunk(*this))return false;
    const U skip=au-sample;
    uint64_t bytes=uint64_t(skip)*fixedSize;
    if(!fixedSize){
        for(U i=0;i<skip;i++){
            if(!(i%256) && cancelled && cancelled())return false;
            const Byte* entry=item(source,sizes,sample+i,4,sizeBuffer);
            if(!entry || !be32(entry))return false;
            bytes+=be32(entry);
        }
    }
    if(bytes>=mediaEnd-cursor)return false;
    remaining-=skip;sample=au;cursor+=bytes;
    return true;
}
size_t Reader::read(uint8_t* out,size_t capacity){
    if(!source || !out || sample>=sizes.count)return 0;
    if(!remaining && !nextChunk(*this))return 0;
    U bytes=fixedSize;
    if(!bytes){
        const Byte* size=item(source,sizes,sample,4,sizeBuffer);
        if(!size)return 0;
        bytes=be32(size);
    }
    if(!bytes || bytes>capacity || !fetch(source,cursor,mediaEnd,out,bytes))return 0;
    cursor+=bytes;--remaining;++sample;
    return bytes;
}
}
