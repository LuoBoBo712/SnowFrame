// Included inside the renderer, after the generated terrain arrays.
// Re-light only when the time changes. Every strip uses the same RGB565 palette.
static const Pixel *lightTable(int day,int second,bool diffuse=false){
    static Pixel table[PaletteSize];
    static bool oldDiffuse=false;
    static int oldDay=-1,oldTime=-1;
    if(oldDay==day&&oldTime==second && oldDiffuse==diffuse)return table;
    oldDiffuse=diffuse;
    oldDay=day;oldTime=second;
    Sun s=sunAt(day,second);
    auto p=atmosphere(s);
    for(int j=0;j<272;++j)
        table[SkyIndex+j]=blend(daily[p.from*272+j],daily[p.to*272+j],(p.weight+4)>>3);
    const float el=float(s.el);
    // Grid convergence at the summit, EPSG:32647. Camera faces grid bearing 54.
    float a=float(s.az-55.42271418);if(a<0)a+=360;
    float east=float(sd(a)*cd(el)),north=float(cd(a)*cd(el)),up=float(sd(el));
    const int k=int(a/15)%24,l=(k+1)%24;
    const float mix=a/15-int(a/15);
    const float twilight=ramp(-10,-2,el),daylight=ramp(-2,22,el);
    const float gold=1-ramp(1.5f,17,el);
    const float bluehour=ramp(-9,-4,el)*(1-ramp(-4,0,el));
    const float threshold=float(ridge(s.az))-.507f;
    const float beam=diffuse?0:ramp(threshold,threshold+2.7f,el);
    const float ar=.155f+.178f*twilight+.219f*daylight+.065f*bluehour;
    const float ag=.219f+.204f*twilight+.201f*daylight-.045f*bluehour;
    const float ab=.351f+.255f*twilight+.106f*daylight;
    const float dr=beam*(.83f+.42f*gold);
    const float dg=beam*(.79f-.025f*gold);
    const float db=beam*(.76f-.46f*gold);
    for(int j=0;j<SkyIndex;j++){
        auto q=facets+30*j;
        float nx=(q[0]-128)/127.f,ny=(q[1]-128)/127.f,nz=(q[2]-128)/127.f;
        float albedo=q[3],ao=q[4]/255.f,snow=q[5]/255.f;
        float ridgeAngle=(q[6+k]*(1-mix)+q[6+l]*mix-128)/1.35f;
        float lit=ramp(-6,7,el-ridgeAngle)*sat(east*nx+north*ny+up*nz);
        float base=ao*(.78f+.24f*nz)+.14f*sat(-nx*.62f-ny*.35f+nz*.69f)*(1-twilight);
        // Softened diffuse response; keep texture in fully sunlit snow.
        float direct=__builtin_sqrtf(lit)*(.88f+.12f*ao);
        float r=__builtin_sqrtf((ar*base)*(ar*base)+(dr*direct)*(dr*direct));
        float g=__builtin_sqrtf((ag*base)*(ag*base)+(dg*direct)*(dg*direct));
        float b=__builtin_sqrtf((ab*base)*(ab*base)+(db*direct)*(db*direct));
        auto tone=[](float x){return int((x>218?218+37*(x-218)/(x-181):x)+.5f);};
        int red=tone(albedo*r*(1.08f-.092f*snow));
        // Low sun is warmer on directly illuminated snow. Preserve the
        // violet bounce in the shaded snow, and return to neutral at 20 deg.
        const float sunset=beam*direct*ramp(-2,1.5f,el)*(1-ramp(9,20,el));
        int green=tone(albedo*g*(1-.073f*sunset));
        int blue=tone(albedo*b*(1-.175f*sunset)*(.96f+.075f*snow));
        table[j]=Pixel(((red>>3)<<11)|((green>>2)<<5)|(blue>>3));
    }
    return table;
}
