#pragma once
#include "gallery.h"
namespace gallery {
inline Status fake{false,false,Card::Ready,false,Card::Ready,false,Card::Ready,Card::Ready};
inline int requests=0, changes=0, probes=0;
inline void probe(){++probes;}
inline Status status(){return fake;}
inline void setDemo(bool on){fake.demo=on;++changes;}
inline void select(bool far){fake.namcha=false;fake.meili=false;fake.far=far;++requests;}
inline void selectNamcha(){fake.namcha=true;fake.meili=fake.far=false;++requests;}
inline void selectMeili(){fake.namcha=false;fake.meili=true;fake.far=false;++requests;}
}
