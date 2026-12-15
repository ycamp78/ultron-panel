// Start and end of speech, in quiet and noisy rooms.
#include "fakes.h"
#include "../../../components/altheon_audio/altheon_vad.h"
static unsigned R=1; static float rnd(void){R=R*1103515245+12345;return ((R>>16)&1023)/1023.0f;}
// noise level, speech level; returns ms after the real end at which the end was noticed (-1 never, -2 started by itself)
static int run(float noise,float speech,int warm){ altheon_vad_t v={0}; int started=0;
 for(int i=0;i<warm;i++) if(altheon_vad_feed(&v,noise*(.8f+.4f*rnd()),20,600)==VAD_STARTED) return -2;
 for(int i=0;i<100;i++){ float s=(i%12<9)?speech*(.5f+.5f*rnd()):noise; if(s<noise)s=noise; altheon_vad_ev_t e=altheon_vad_feed(&v,s,20,600); if(e==VAD_STARTED)started=1; if(e==VAD_ENDED) return -3; }
 if(!started) return -4;
 for(int i=0;i<400;i++) if(altheon_vad_feed(&v,noise*(.8f+.4f*rnd()),20,600)==VAD_ENDED) return (i+1)*20; return -1; }
int main(void){ printf("== Voice detection ==\n"); struct{float n,s;const char*m;} T[]={{.001f,.1f,"quiet room"},{.004f,.04f,"soft voice"},{.02f,.15f,"fan"},{.03f,.2f,"noise the old fixed level never ended on"},{.001f,.5f,"loud voice"}};
 for(int i=0;i<5;i++){int e=run(T[i].n,T[i].s,150); printf("   %s: %d ms\n",T[i].m,e); CHECK(e>=560&&e<=1000,T[i].m);}
 { altheon_vad_t v={0}; int st=0; for(int i=0;i<50;i++)altheon_vad_feed(&v,.002f,20,600); altheon_vad_feed(&v,.5f,20,600); altheon_vad_feed(&v,.5f,20,600); for(int i=0;i<50;i++) if(altheon_vad_feed(&v,.002f,20,600)!=VAD_QUIET)st=1; CHECK(!st,"a click is not speech"); }
 T_SUMMARY("vad"); }
