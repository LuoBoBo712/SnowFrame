// Render the on-board 30 s demo at native speed.
// Reuse the 20-column guard-checked display code with each scene at neutral tilt.
#define main stills_driver
#include "projection.cpp"
#undef main
#include "../board/main/gallery_time.h"
#include "../board/main/wide_meta.h"
int main(int argc,char** argv){
#ifdef _WIN32
 if(_setmode(_fileno(stdout),_O_BINARY)==-1)fail("binary stdout failed");
#endif
 if(argc!=2)return 2;
 const int choice=std::atoi(argv[1]);
 if(choice==0 && !loadClose())return 2;
 if(choice==2 && !loadEast())return 2;
 if(choice==1){
    alignas(16) static unsigned char widePack[wideSize];
    auto f=std::fopen("board/main/GGINSTALL.BIN","rb");
    if(!f || std::fread(widePack,1,wideSize,f)!=wideSize || std::fgetc(f)!=EOF)return 3;
    std::fclose(f);
    if(!snow::selectWide(true,widePack))return 3;
 }
 snow::animateSun=true;
 for(unsigned i=0;i<900;i++){
    float r=i*(6.28318530718f/900);
    second=gallery::demoSecond(day,i*1000/30);
    snow::View v={0,0};
    draw(front,v,sinf(r),false);
    std::copy_n(front,count,frame);
    expand();
    if(fwrite(rgb,1,sizeof rgb,stdout)!=sizeof rgb)return 3;
 }
 return 0;
}
