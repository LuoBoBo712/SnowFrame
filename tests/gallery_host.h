#pragma once
#include "gallery.h"
namespace gallery {
inline Status fake{false,false,Card::Ready,false,Card::Ready};
inline int requests=0, changes=0;
inline Status status(){return fake;}
inline void setDemo(bool on){fake.demo=on;++changes;}
inline void select(bool far){fake.meili=false;fake.far=far;++requests;}
inline void selectMeili(){fake.meili=true;fake.far=false;++requests;}
}
