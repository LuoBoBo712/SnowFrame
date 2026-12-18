// Render the on-board 30 s demo at native speed.
// Reuse the 20-column guard-checked display code with a continuous tilt.
#define main stills_driver
#include "projection.cpp"
#undef main
#include "../board/main/gallery_time.h"
int main(){
#ifdef _WIN32
 if(_setmode(_fileno(stdout),_O_BINARY)==-1)fail("binary stdout failed");
#endif
 if(!loadEast())return 2;
 for(unsigned i=0;i<900;i++){
    float r=i*(6.28318530718f/900);
    second=gallery::demoSecond(day,i*1000/30);
    // Keep the summit near centre, then let the foreground travel further.
    snow::View v={.62f*sinf(2*r)*sinf(r),-.48f*sinf(3*r)};
    draw(front,v,sinf(r),false);
    std::copy_n(front,count,frame);
    expand();
    if(fwrite(rgb,1,sizeof rgb,stdout)!=sizeof rgb)return 3;
 }
 return 0;
}
