// Start and end of speech, in quiet and noisy rooms.
#include "fakes.h"
#include "../../../components/altheon_audio/altheon_vad.h"
#include "../../../components/altheon_audio/altheon_level.h"
static float SENS;
static unsigned R=1; static float rnd(void){R=R*1103515245+12345;return ((R>>16)&1023)/1023.0f;}
// noise level, speech level; returns ms after the real end at which the end was noticed (-1 never, -2 started by itself)
static int run(float noise,float speech,int warm){ altheon_vad_t v={.sens=SENS}; int started=0;
 for(int i=0;i<warm;i++) if(altheon_vad_feed(&v,noise*(.8f+.4f*rnd()),20,600)==VAD_STARTED) return -2;
 for(int i=0;i<100;i++){ float s=(i%12<9)?speech*(.5f+.5f*rnd()):noise; if(s<noise)s=noise; altheon_vad_ev_t e=altheon_vad_feed(&v,s,20,600); if(e==VAD_STARTED)started=1; if(e==VAD_ENDED) return -3; }
 if(!started) return -4;
 for(int i=0;i<400;i++) if(altheon_vad_feed(&v,noise*(.8f+.4f*rnd()),20,600)==VAD_ENDED) return (i+1)*20; return -1; }
int main(void){ printf("== Voice detection ==\n"); struct{float n,s;const char*m;} T[]={{.001f,.1f,"quiet room"},{.004f,.04f,"soft voice"},{.02f,.15f,"fan"},{.03f,.2f,"noise the old fixed level never ended on"},{.001f,.5f,"loud voice"}};
 for(int i=0;i<5;i++){int e=run(T[i].n,T[i].s,150); printf("   %s: %d ms\n",T[i].m,e); CHECK(e>=560&&e<=1000,T[i].m);}
 { altheon_vad_t v={0}; int st=0; for(int i=0;i<50;i++)altheon_vad_feed(&v,.002f,20,600); altheon_vad_feed(&v,.5f,20,600); altheon_vad_feed(&v,.5f,20,600); for(int i=0;i<50;i++) if(altheon_vad_feed(&v,.002f,20,600)!=VAD_QUIET)st=1; CHECK(!st,"a click is not speech"); }
 int far0=run(.0012f,.0065f,150); SENS=.7f; int far1=run(.0012f,.0105f,150),n1=run(.0017f,.0105f,150); SENS=.45f; int far2=run(.0012f,.0065f,150);
 printf("   far voice, near/room/far setting: %d / %d / %d ms\n",far0,far1,far2); CHECK(far0==-4&&far1>0&&n1>0&&far2>0,"a voice across the room is missed on near, heard on far");
 for(int k=0;k<2;k++){ SENS=k?.45f:.7f; for(int i=0;i<5;i++){int e=run(T[i].n,T[i].s,150); CHECK(e>=560&&e<=1200,T[i].m);} altheon_vad_t v={.sens=SENS}; int st=0; for(int i=0;i<3000;i++) st+=altheon_vad_feed(&v,.003f*(.8f+.4f*rnd()),20,600)==VAD_STARTED; CHECK(!st,"a minute of room noise alone starts nothing"); }
 { static int16_t s[32000]; float a=0; for(int i=0;i<32000;i++) s[i]=(int16_t)(700*sinf(i*.17f)); float g=altheon_lift(s,32000); int top=0; for(int i=0;i<32000;i++) if(abs(s[i])>top) top=abs(s[i]); CHECK(g>7.9f&&top>5000&&top<6000,"quiet recording made 8 times louder");
   for(int i=0;i<32000;i++) s[i]=(int16_t)(20000*sinf(i*.17f)); CHECK(altheon_lift(s,32000)==1&&s[9]==(int16_t)(20000*sinf(9*.17f)),"a loud one is left alone");
   for(int i=0;i<32000;i++) s[i]=(int16_t)(900*sinf(i*.17f)); s[5000]=30000; s[5001]=-30000; altheon_lift(s,32000); CHECK(s[5000]>24000&&s[5001]<-24000,"a click can't overflow");
   altheon_hp_t h={0}; double lo=0,hi=0; for(int i=0;i<24000;i++) s[i]=(int16_t)(8000*sinf(6.2832f*30*i/24000)); altheon_hp(&h,s,24000); for(int i=4000;i<24000;i++) lo+=abs(s[i]); h=(altheon_hp_t){0}; for(int i=0;i<24000;i++) s[i]=(int16_t)(8000*sinf(6.2832f*600*i/24000)); altheon_hp(&h,s,24000); for(int i=4000;i<24000;i++) hi+=abs(s[i]); CHECK(lo*3<hi&&hi/20000>4800,"rumble removed, voice kept"); }
 T_SUMMARY("vad"); }
