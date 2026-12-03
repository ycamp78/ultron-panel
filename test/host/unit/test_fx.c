// Altheon's chamber effect: safe, bounded, does what it says.
#include "fakes.h"
#include <math.h>
#include "../../../components/altheon_audio/altheon_fx.c"
static double rms(const int16_t *x,size_t n){double a=0;for(size_t i=0;i<n;i++)a+=(double)x[i]*x[i];return sqrt(a/n);}
static altheon_fx_t fx;
int main(void){
  printf("== Altheon chamber effect ==\n");
  enum{N=24000}; static int16_t a[N],b[N];
  for(int i=0;i<N;i++) a[i]=(int16_t)(8000*sin(2*M_PI*440*i/24000.0));
  memcpy(b,a,sizeof a); altheon_fx_init(&fx,24000,false); altheon_fx_process(&fx,b,N);
  CHECK(!memcmp(a,b,sizeof a),"effect off: audio untouched");
  altheon_fx_init(&fx,24000,true); memset(b,0,sizeof b); altheon_fx_process(&fx,b,N);
  CHECK(rms(b,N)==0,"silence stays silent (no hiss)");
  memset(b,0,sizeof b); b[0]=20000; altheon_fx_process(&fx,b,N);
  double early=rms(b+100,2400), late=rms(b+12000,2400);
  CHECK(early>10 && late<early/20,"short room: tail rings, then dies away (<0.5 s)");
  altheon_fx_init(&fx,24000,true);
  for(int i=0;i<N;i++) b[i]=(int16_t)(6000*sin(2*M_PI*150*i/24000.0)); double in150=rms(b,N); altheon_fx_process(&fx,b,N); double out150=rms(b+2400,N-2400);
  altheon_fx_init(&fx,24000,true);
  for(int i=0;i<N;i++) b[i]=(int16_t)(6000*sin(2*M_PI*1000*i/24000.0)); double in1k=rms(b,N); altheon_fx_process(&fx,b,N); double out1k=rms(b+2400,N-2400);
  printf("   gain 150 Hz %.2f, 1 kHz %.2f\n",out150/in150,out1k/in1k);
  CHECK(out150/in150 > 1.15*out1k/in1k,"adds depth: lows lifted relative to mids");
  CHECK(out1k/in1k>0.6 && out1k/in1k<1.6,"voice level stays about the same");
  altheon_fx_init(&fx,24000,true);
  for(int i=0;i<N;i++) b[i]=(i/40)%2?32767:-32768; altheon_fx_process(&fx,b,N);
  int wrapped=0; for(int i=1;i<N;i++) if(abs(b[i]-b[i-1])>60000) wrapped++;
  CHECK(wrapped<N/100,"full-scale input saturates instead of wrapping around");
  altheon_fx_init(&fx,24000,true); memcpy(b,a,sizeof a); altheon_fx_process(&fx,b,N);
  altheon_fx_reset(&fx); static int16_t c[N]; memcpy(c,a,sizeof a); altheon_fx_init(&fx,24000,true); altheon_fx_process(&fx,c,N);
  altheon_fx_reset(&fx); memset(b,0,sizeof b); altheon_fx_process(&fx,b,1000);
  CHECK(rms(b,1000)==0 && rms(c,N)>0,"reset between replies: no tail carried over");
  altheon_fx_init(&fx,16000,true); memcpy(b,a,sizeof a); altheon_fx_process(&fx,b,N); CHECK(rms(b,N)>0,"other sample rates handled");
  altheon_fx_process(NULL,b,10); altheon_fx_process(&fx,NULL,10); CHECK(1,"NULL inputs ignored safely");
  T_SUMMARY("fx");
}
