#pragma once
#include <stdint.h>
namespace board {
struct Supply {
    bool valid=false,external=false,present=false,discharge=false;
    int percent=-1;
    bool batteryOnly()const{return valid && present && !external;}
    bool critical()const{return batteryOnly() && discharge && percent>=0 && percent<5;}
};
// AXP2101 status at 0x00/0x01 and fuel gauge at 0xA4. Do not treat a
// communication error, absent battery or uninitialised gauge as empty.
inline Supply readSupply(unsigned s1,unsigned s2,int soc,int mv){
    if(s1>=255 || s2>=255)return {};
    const unsigned mode=(s2>>5)&3;
    bool ext=(s1&0x20)||mode==1;
    bool pack=s1&8;
    bool draining=mode==2;
    if(mode==3 || (!ext && !pack))return {};
    // A4 resets to zero on power-up. A high cell voltage with zero SOC
    // is inconsistent. Report unknown instead of shutting down on that.
    if(mv<2000 || mv>4650 || (soc==0 && mv>3700))soc=-1;
    return {true,ext,pack,draining,pack && soc>=0 && soc<=100?soc:-1};
}
// AXP2101 PWRON events, REG 41h enable / 49h status (W1C).
enum class KeyAction { None,Toggle,Held,Off };
struct PowerKey {
    static constexpr uint8_t down=2,up=1,shortPress=8,longPress=4;
    static constexpr uint8_t mask=down|up|shortPress|longPress;
    static constexpr uint8_t level(uint8_t reg){return (reg&~0x30u)|0x20u;} // 2 s
    static constexpr uint8_t offMode(uint8_t reg){return (reg&~3u)|2u;} // no reboot
    bool armed=false,held=false,released=false;
    uint32_t began=0,ended=0;
    KeyAction accept(uint8_t irq,uint32_t now){
        if(irq==0xff)return KeyAction::None;
        if(armed && (uint32_t(now-began)>12000 ||
           (released && uint32_t(now-ended)>200)))armed=held=released=false;
        if(irq&down){armed=true;held=released=false;began=now;}
        // Ignore the tail of a press used to turn on the device. A long
        // press consumes the entire gesture, including its later release.
        if(!armed)return KeyAction::None;
        if(irq&up){released=true;ended=now;}
        if(held || (irq&longPress)){
            if(released){armed=held=false;return KeyAction::Off;}
            if(!held){held=true;return KeyAction::Held;}
            return KeyAction::None;
        }
        if(irq&shortPress){armed=false;return KeyAction::Toggle;}
        return KeyAction::None;
    }
};
struct PowerPolicy {
    static constexpr uint32_t timeout=120000;
    uint32_t idleSince=0,lowSince=0;
    unsigned lowSamples=0;
    bool asleep=false;
    uint32_t previous=0;
    bool observe(const Supply& p,uint32_t now){
        if(uint32_t(now-previous)>1600)lowSamples=0;
        previous=now;
        if(!p.critical()){lowSamples=0;return false;}
        if(!lowSamples)lowSince=now;
        if(lowSamples<10)++lowSamples;
        // Poll every second and insist on corroborated low readings.
        return lowSamples>=4 && uint32_t(now-lowSince)>=3000;
    }
    bool knownSource=false,wasExternal=false;
    void update(const Supply& p,uint32_t now,bool interaction,bool wake,bool toggle=false){
        // USB is a wake event only on insertion. A failed read must not
        // fabricate an unplug/replug cycle while the display is dark.
        const bool plugged=p.valid && knownSource && !wasExternal && p.external;
        if(p.valid){
            if(!knownSource || wasExternal!=p.external)idleSince=now;
            wasExternal=p.external;knownSource=true;
        }
        if(toggle){
            asleep=!asleep;idleSince=now;
        }else if(wake || plugged){
            asleep=false;idleSince=now;
        }else if(!asleep){
            if(!p.batteryOnly() || interaction)idleSince=now;
            else if(uint32_t(now-idleSince)>=timeout)asleep=true;
        }
    }
};
}
