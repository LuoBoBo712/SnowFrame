// Real RGB565 renderer and scene file, fixed viewpoint for color comparison.
#define main stills_driver
#include "projection.cpp"
#undef main
int main(){
#ifdef _WIN32
 if(_setmode(_fileno(stdout),_O_BINARY)==-1)fail("binary stdout failed");
#endif
 if(!loadEast())return 2;
 day=20802;
 const auto e=snow::events(day);
 const int knots[]={e.first-2580,e.first-1040,e.first-110,e.first,int(snow::crossing(day,false,0)+.5),e.morning,
                    int(snow::crossing(day,false,4)+.5),int(snow::crossing(day,false,9)+.5)};
 constexpr int at[]={0,78,155,174,294,344,399,449};
 for(int i=0;i<450;i++){
    int k=0;
    while(i>at[k+1])++k;
    second=knots[k]+(knots[k+1]-knots[k])*(i-at[k])/(at[k+1]-at[k]);
    draw(front,{0,0},0,false);
    std::copy_n(front,count,frame);
    expand();
    if(fwrite(rgb,1,sizeof rgb,stdout)!=sizeof rgb)return 3;
 }
 return 0;
}
