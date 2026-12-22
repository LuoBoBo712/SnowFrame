#include "play_order.h"
#include <cassert>
#include <climits>
#include <cstdio>

using music::Mode;
using music::PlayOrder;
using music::maxTracks;

static_assert(sizeof(PlayOrder)<=maxTracks+24);
static_assert(maxTracks>=96);

static void standard(){
    PlayOrder order;
    Mode modes[]={Mode::Once,Mode::RepeatOne,Mode::RepeatAll};
    for(int count=1;count<=maxTracks;++count){
        for(int i=0;i<count;++i){
            assert(order.next(Mode::Once,count,i,1,true,0)==-1);
            assert(order.next(Mode::RepeatOne,count,i,1,true,0)==i);
            assert(order.next(Mode::RepeatAll,count,i,1,true,0)==(i+1)%count);
            for(Mode mode:modes){
                assert(order.next(mode,count,i,-1,false,0)==(i+count-1)%count);
                assert(order.next(mode,count,i,1,false,0)==(i+1)%count);
            }
        }
    }
    std::puts("PASS once, repeat one, repeat all, manual skip and wrap at every size");
}

static void shuffle(int count,int start,uint32_t seed){
    PlayOrder order;
    constexpr int rounds=32;
    int history[maxTracks*rounds];
    const int total=count*rounds;
    int current=start;
    for(int turn=0;turn<rounds;++turn){
        bool seen[maxTracks]={};
        for(int k=0;k<count;++k){
            const int i=turn*count+k;
            if(i){
                int previous=current;
                current=order.next(Mode::Shuffle,count,current,1,i%2==1,i==1?seed:unsigned(i));
                assert(count==1 || current!=previous);
            }
            assert(current>=0 && current<count && !seen[current]);
            seen[current]=true;
            history[i]=current;
        }
        for(int i=0;i<count;++i)assert(seen[i]);
    }
    // The order should survive arbitrary entropy supplied by later calls.
    for(int i=total-2;i>=0;--i){
        current=order.next(Mode::Shuffle,count,current,-1,false,unsigned(i));
        assert(current==history[i]);
    }
    for(int i=1;i<total;++i){
        current=order.next(Mode::Shuffle,count,current,1,true,0);
        assert(current==history[i]);
    }
    // The first action after a selection may itself be Previous.
    order.reset();
    current=order.next(Mode::Shuffle,count,start,-1,false,seed);
    assert(current>=0 && current<count && (count==1 || current!=start));
    assert(order.next(Mode::Shuffle,count,current,1,false,0)==start);
}

static void invalidAndReset(){
    PlayOrder order;
    constexpr auto mode=Mode::Shuffle;
    int current=order.next(mode,5,2,1,false,91);
    auto saved=order;
    assert(order.next(mode,0,0,1,true,0)==-1);
    assert(order.next(mode,-1,0,1,true,0)==-1);
    assert(order.next(mode,INT_MAX,0,1,true,0)==-1);
    assert(order.next(mode,maxTracks+1,1,1,false,0)==-1);
    assert(order.next(mode,5,INT_MIN,1,true,0)==-1);
    assert(order.next(mode,5,5,1,true,0)==-1);
    assert(order.next(mode,5,1,0,false,0)==-1);
    assert(order.next(mode,5,1,INT_MIN,false,0)==-1);
    assert(order.next(mode,5,1,INT_MAX,false,0)==-1);
    assert(order.next(mode,5,1,-1,true,0)==-1);
    assert(order.next(static_cast<Mode>(99),5,1,1,true,0)==-1);
    int expectedNext=saved.next(mode,5,current,1,true,0);
    current=order.next(mode,5,current,1,true,0);
    assert(current==expectedNext);
    for(int i=0;i<4;++i){
        // Explicit reset, new count, external selection, changed mode.
        if(i==0)order.reset();
        if(i==1)current=0;
        if(i==2)current=(current+1)%4;
        if(i==3)current=order.next(Mode::RepeatOne,4,current,1,true,0);
        PlayOrder fresh;
        int count=i?4:5;
        for(int j=0;j<15;++j){
            int expected=fresh.next(mode,count,current,1,false,95+i);
            current=order.next(mode,count,current,1,true,95+i);
            assert(current==expected);
        }
    }
    std::puts("PASS invalid requests, reset, mode changes, count changes and reselection");
}

static void variety(){
    // In a small library each distinct first/last pair should be plausible.
    constexpr int count=5, trials=20000;
    int pairs[count][count]={};
    for(uint32_t i=0;i<trials;++i){
        PlayOrder order;
        int current=0, first=-1;
        for(int k=1;k<2*count;++k){
            current=order.next(Mode::Shuffle,count,current,1,true,i*0x9e3779b9u);
            if(k==count)first=current;
        }
        ++pairs[first][current];
    }
    for(int i=0;i<count;++i)for(int j=0;j<count;++j){
        if(i==j)assert(!pairs[i][j]);
        else assert(pairs[i][j]>750 && pairs[i][j]<1250);
    }
    std::puts("PASS 20,000 fixed seeds, all 20 possible five-track first/last pairs within 25% of expected");
}

int main(){
    standard();
    const uint32_t seeds[]={0,1,0xffffffffu,0x85ebca6bu,0xdeadbeefu,0x61c88647u};
    for(int n=1;n<=maxTracks;++n){
        for(uint32_t seed:seeds){
            shuffle(n,0,seed);
            shuffle(n,n-1,seed);
            shuffle(n,n/2,seed);
        }
    }
    std::printf("PASS 1..%d tracks x 6 seeds x 3 starting positions x 32 rounds, unique permutations and boundary checks\n",maxTracks);
    std::puts("PASS previous and next retrace complete history across rounds, including initial previous");
    invalidAndReset();
    variety();
    std::printf("PlayOrder uses %u bytes, no heap or file access\n",unsigned(sizeof(PlayOrder)));
}
