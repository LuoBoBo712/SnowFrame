#include "power.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace board;
int main(){
    const auto pack=readSupply(8,64,35,3800),usb=readSupply(0x28,64,3,3456);
    const auto low=readSupply(8,64,4,3310);
    assert(pack.batteryOnly() && !usb.batteryOnly() && usb.external);
    assert(low.critical() && readSupply(8,64,0,3300).critical());
    assert(readSupply(8,64,0,3930).percent<0);
    assert(readSupply(8,64,101,3800).percent<0);
    for(auto invalid : {usb,pack,Supply{},readSupply(8,32,3,3333),readSupply(8,8,2,3300),
          readSupply(8,64,5,3451),readSupply(0,64,0,3200),readSupply(8,64,1,0),
          readSupply(8,64,255,3300),readSupply(8,255,3,3333),readSupply(255,64,0,3155),
          readSupply(8,64,-1,3300),readSupply(8,96,1,3333)}){
        assert(!invalid.critical());
        PowerPolicy f;
        for(int i=0;i<3;i++)assert(!f.observe(low,i*1000));
        assert(!f.observe(invalid,3000));
        for(int i=4;i<7;i++)assert(!f.observe(low,i*1000));
        assert(f.observe(low,7000));
        assert(!f.observe(low,11000));
    }
    for(unsigned t:{0u,0xffff5000u}){
        PowerPolicy f;
        f.update(usb,t,false,false);f.update(usb,t+300000,false,false);assert(!f.asleep);
        f.update(pack,t+300001,false,false);
        f.update(pack,t+400000,true,false);
        f.update(pack,t+519999,false,false);assert(!f.asleep);
        f.update(pack,t+520000,false,false);assert(f.asleep);
        f.update({},t+520100,false,false);assert(f.asleep);
        f.update(pack,t+520200,false,true);assert(!f.asleep);
        f.update(pack,t+640200,false,false);assert(f.asleep);
        f.update(usb,t+640201,false,false);assert(!f.asleep);
        f.update(pack,t+640202,false,false);f.update({},t+770000,false,false);assert(!f.asleep);
        PowerPolicy b;
        b.update(pack,t,true,false);b.update(pack,t+119999,false,false);assert(!b.asleep);
        b.update(pack,t+120000,false,false);assert(b.asleep);
        for(int i=0;i<4;i++)assert(b.observe(low,t+i*1000)==(i==3));
    }
    using A=KeyAction;
    using K=PowerKey;
    for(int i=0;i<256;++i){
        assert((K::level(i)&0x30)==0x20);
        assert((K::level(i)&~0x30)==(i&~0x30));
        assert((K::offMode(i)&3)==2);
        assert((K::offMode(i)&~3)==(i&~3));
    }
    for(unsigned t:{0u,0xffffff80u}){
        K k;
        // No negative edge has occurred since boot.
        for(unsigned irq:{0xffu,0x80u,1u,4u,5u,8u,9u})
            assert(k.accept(irq,t)==A::None);
        assert(k.accept(0x0b,t)==A::Toggle);
        assert(k.accept(9,t+60)==A::None);
        assert(k.accept(2,t+120)==A::None);
        assert(k.accept(9,t+280)==A::Toggle);
        assert(k.accept(2,t+400)==A::None);
        assert(k.accept(1,t+480)==A::None);
        assert(k.accept(8,t+530)==A::Toggle);
        assert(k.accept(2,t+700)==A::None);
        assert(k.accept(0xff,t+740)==A::None);
        assert(k.accept(0,t+2650)==A::None);
        assert(k.accept(4,t+2700)==A::Held && k.held);
        assert(k.accept(8,t+2750)==A::None && k.held);
        assert(k.accept(1,t+2800)==A::Off && !k.held);
        assert(k.accept(5,t+2850)==A::None);
        assert(k.accept(2,t+3000)==A::None);
        assert(k.accept(5,t+5030)==A::Off);
        assert(k.accept(2,t+5100)==A::None);
        assert(k.accept(9,t+17200)==A::None);
        for(const auto p:{pack,usb}){
            PowerPolicy f;
            f.update(p,t,false,false);
            f.update(p,t+10,true,true,true);assert(f.asleep);
            f.update(p,t+40,false,false);assert(f.asleep);
            f.update({},t+80,false,false);
            f.update(p,t+150000,true,false);assert(f.asleep);
            f.update(p,t+150200,false,false,true);assert(!f.asleep);
            f.update(p,t+270199,false,false);assert(!f.asleep);
            f.update(p,t+270200,false,false);assert(f.asleep==p.batteryOnly());
            if(p.external)f.update(p,t+270400,false,false,true);
            assert(f.asleep);
            f.update(p,t+270900,false,true);assert(!f.asleep);
            f.update(p,t+271000,false,false,true);assert(f.asleep);
            f.update(pack,t+271500,false,false);assert(f.asleep);
            f.update(usb,t+272500,false,false);assert(!f.asleep);
        }
    }
    puts("PASS PWRON short toggle on USB and battery, touch and replug, boot, repeated IRQ, long press then release, rollover, 256 register masks.");
    puts("PASS 120 s idle, interaction, USB/press wake, wrap, stale/invalid SOC, 5% boundary, four consecutive discharge samples.");
}