#include "contact.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using G=board::Contact;
int main(){
  for(unsigned epoch:{0u,4294967231u}){
    for(int mode=0;mode<7;++mode){
      G g;int taps=0,recenters=0;
      for(unsigned t=0;t<=3100;t+=10){
        bool active=t<100, multi=false;
        switch(mode){
          case 1:active=(t<2400 && t%70==0);break; // repeated active/release
          case 2:active=t<2100;break;
          case 3:active=t==0;break; // tap followed by silence
          case 4:active=t<450;multi=t==130;break;
          case 5:active=t<170;break; // drag
          case 6:active=t<100 || (t>=360 && t<460);break;
        }
        auto event=g.step(epoch+t,mode!=3||!t,active,multi,mode==5?int(t)+10:10,12);
        taps+=event==G::Tap;recenters+=event==G::Center;
      }
      assert(taps==(mode==0||mode==3?1:mode==6?2:0));
      assert(recenters==(mode==1||mode==2?1:0));
    }
  }
  puts("14 contact tests passed");
}
