#pragma once
#include "gallery.h"
#include <array>
#include <cassert>
namespace gallery {
inline Status fake=[]{
    Status value{};
    value.scene=Close;
    value.card=value.closeCard=Card::Ready;
    return value;
}();
inline std::array<Card,28> worlds=[]{
    std::array<Card,28> states{};
    states.fill(Card::Ready);
    return states;
}();
inline int requests=0, changes=0, probes=0;
inline void probe(){++probes;}
inline Status status(){return fake;}
inline void setDemo(bool on){fake.demo=on;++changes;}
inline Card availability(int id){
    if(id==Meili)return Card::Ready;
    if(id==Close)return fake.closeCard;
    if(id==Wide)return fake.card;
    assert(id>=4 && id<32);
    return worlds[id-4];
}
inline void selectScene(int id){
    assert(availability(id)==Card::Ready);
    fake.scene=id;fake.meili=id==Meili;fake.far=id==Wide;
    ++requests;
}
}
