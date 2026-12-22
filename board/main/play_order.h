#pragma once
#include "music.h"

namespace music {
// The music worker owns the order. A round is reproducible from its number
// and the seed, so Previous can cross a boundary and Next can retrace it
// without keeping a growing history or using another TF file.
class PlayOrder {
    static_assert(maxTracks>0 && maxTracks<=256);
    uint8_t deck[maxTracks]{};
    int size=0, origin=0, position=0;
    uint32_t seed=0, round=0;

    static unsigned draw(uint32_t& s,unsigned limit){
        // xorshift32 needs a nonzero state. Use the upper product bits
        // to map its output to [0,limit).
        if(!s)s=0xa341316cu;
        s^=s<<13;
        s^=s>>17;
        s^=s<<5;
        return unsigned((uint64_t(s)*limit)>>32);
    }
    int first(uint32_t number,uint32_t& stream)const{
        stream=seed+number*0x9e3779b9u;
        const int pick=int(draw(stream,size));
        // For two tracks only strict alternation avoids a boundary repeat.
        return (!number || size==2)?origin:pick;
    }
    void swapAt(int i,int j){
        uint8_t a=deck[i];deck[i]=deck[j];deck[j]=a;
    }
    void build(){
        for(int i=0;i<size;++i)deck[i]=uint8_t(i);
        uint32_t s,preview;
        swapAt(0,first(round,s));
        for(int i=size-1;i>1;--i)swapAt(i,1+int(draw(s,i)));
        // Keep both first tracks stable. A collision can only happen
        // with at least three songs, leaving room to swap within this round.
        if(deck[size-1]==first(round+1,preview))swapAt(size-1,1+int(draw(s,size-2)));
    }
public:
    void reset(){size=0;}
    // Return a zero-based index, or -1 for a stop or invalid request.
    int next(Mode mode,int count,int index,int step,bool automatic,uint32_t entropy){
        if(count<1 || count>maxTracks || index<0 || index>=count ||
           (step!=1 && step!=-1) || (automatic && step!=1))return -1;
        switch(mode){
        case Mode::Once:
        case Mode::RepeatOne:
        case Mode::RepeatAll:
            reset();
            if(automatic && mode==Mode::Once)return -1;
            if(automatic && mode==Mode::RepeatOne)return index;
            return (index+step+count)%count;
        case Mode::Shuffle:
            break;
        default:
            return -1;
        }
        if(count==1){reset();return index;}
        if(count!=size || deck[position]!=index){
            size=count;origin=index;position=0;
            seed=entropy;round=0;
            build();
        }
        position+=step;
        if(position==size){++round;position=0;build();}
        if(position<0){--round;position=size-1;build();}
        return deck[position];
    }
};
}
