#pragma once
namespace board {
// CST9220 can interleave empty packets with fresh contacts during a single
// press. Commit once on a settled release. No previous packet is reused to
// infer a hold. A real, current single-finger sample must confirm it.
struct Contact {
    enum Result { None,Tap,Center };
    bool down=false,blocked=false,moved=false;
    unsigned start=0,seen=0,lastPoll=0;
    int x0=0,y0=0;
    bool poll(unsigned now)const{
        return down && now-seen>=60 && now-lastPoll>=40;
    }
    Result step(unsigned now,bool valid,bool active,bool multiple,int x,int y,bool quickRelease=false){
        if(valid){
            lastPoll=now;
            if(multiple){
                blocked=down=true;
                seen=now;
                return None;
            }
            if(active){
                if(!down){
                    down=true; blocked=false; moved=false;
                    start=now;x0=x;y0=y;
                }
                seen=now;
                int dx=x-x0,dy=y-y0;
                if(dx*dx+dy*dy>24*24)moved=true;
                if(!blocked && !moved && now-start>=1400){
                    blocked=true;
                    return Center;
                }
                return None;
            }
        }
        if(down && now-seen>=(quickRelease?50u:105u)){
            bool tap=!blocked&&!moved&&seen-start<=450;
            down=false;blocked=false;
            return tap?Tap:None;
        }
        return None;
    }
};
}
