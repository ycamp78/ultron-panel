// Realtime voice engine: messages, URL, event parsing, base64 audio.
#include "fakes.h"
#include "../../../components/altheon_audio/altheon_rt.c"
static size_t got; static uint8_t last[64];
static void sink(const uint8_t *p,size_t n,void*c){(void)c; if(n<=sizeof last) memcpy(last,p,n); got+=n;}
static const char *field(const char *j,const char *k){ return strstr(j,k); }
int main(void){
  printf("== Realtime voices (OpenAI gpt-realtime-2.1-mini) ==\n");
  char u[200];
  CHECK(!altheon_rt_url("https://api.openai.com/v1",NULL,u,sizeof u) && !strcmp(u,"wss://api.openai.com/v1/realtime?model=gpt-realtime-2.1-mini"),"API base -> realtime WebSocket URL");
  CHECK(!altheon_rt_url("https://api.openai.com/v1/","m",u,sizeof u) && !strcmp(u,"wss://api.openai.com/v1/realtime?model=m"),"trailing slash trimmed, custom model");
  CHECK(!altheon_rt_url("http://192.168.1.5:8000/v1",NULL,u,sizeof u) && !strncmp(u,"ws://192.168.1.5:8000/v1/realtime",33),"local http server -> ws://");
  CHECK(altheon_rt_url("",NULL,u,sizeof u)<0 && altheon_rt_url("https://x",NULL,u,10)<0,"empty base / tiny buffer refused");
  CHECK(!strcmp(altheon_rt_voice_migrate("onyx"),"cedar") && !strcmp(altheon_rt_voice_migrate("fable"),"ballad") && !strcmp(altheon_rt_voice_migrate("nova"),"marin"),"retired Speech-API voices mapped to realtime voices");
  CHECK(!strcmp(altheon_rt_voice_migrate("ballad"),"ballad") && !strcmp(altheon_rt_voice_migrate(NULL),"marin"),"valid voice kept, missing -> marin");
  char *s=altheon_rt_session_update("fable","Refined, polite male voice of an experienced personal butler.");
  CHECK(s && field(s,"\"type\":\"session.update\"") && field(s,"\"type\":\"realtime\""),"session.update for a realtime session");
  CHECK(field(s,"\"voice\":\"ballad\"") && field(s,"\"rate\":24000") && field(s,"\"audio/pcm\""),"voice migrated + PCM 24 kHz matches the speaker");
  CHECK(field(s,"word for word") && field(s,"Never answer it") && field(s,"butler"),"instructions: read verbatim + character style");
  CHECK(field(s,"same voice, timbre, pitch, pace and personality in every language")!=NULL,"same voice identity in every language");
  CHECK(field(s,"\"output_modalities\":[\"audio\"]"),"audio-only output");
  free(s);
  char *it=altheon_rt_item("Ciao \"Marco\",\nè pronto il caffè ☕");
  cJSON *r=cJSON_Parse(it);
  const cJSON *c=cJSON_GetObjectItem(cJSON_GetObjectItem(r,"item"),"content");
  const cJSON *t=cJSON_GetObjectItem(c?c->child:NULL,"text");
  CHECK(r && t && !strcmp(t->valuestring,"Ciao \"Marco\",\nè pronto il caffè ☕"),"reply text with quotes/newline/accents/emoji survives JSON round-trip");
  cJSON_Delete(r); free(it);
  char *rc=altheon_rt_response_create(); CHECK(rc && field(rc,"response.create"),"response.create"); free(rc);
  uint8_t o[16];
  CHECK(altheon_rt_b64_decode("AAEC/w==",8,o,sizeof o)==4 && o[0]==0 && o[1]==1 && o[2]==2 && o[3]==255,"base64 decode with padding");
  CHECK(altheon_rt_b64_decode("AAE",3,o,sizeof o)==2,"base64 decode without padding");
  CHECK(altheon_rt_b64_decode("AA!A",4,o,sizeof o)<0,"invalid base64 refused");
  CHECK(altheon_rt_b64_decode("AAAAAAAA",8,o,2)<0,"decode never overflows the output buffer");
  char err[64]="";
  const char *d1="{\"type\":\"response.output_audio.delta\",\"delta\":\"AAEC/w==\"}";
  got=0; CHECK(altheon_rt_handle_event(d1,strlen(d1),sink,NULL,err,sizeof err)==RT_EV_AUDIO && got==4 && last[3]==255,"audio delta decoded to PCM and played");
  const char *d2="{\"type\":\"response.output_audio.delta\",\"delta\":\"AAEC\"}";
  got=0; altheon_rt_handle_event(d2,strlen(d2),sink,NULL,err,sizeof err); CHECK(got==2,"odd byte count trimmed to whole 16-bit samples");
  const char *d3="{\"type\":\"response.audio.delta\",\"delta\":\"AAA=\"}";
  CHECK(altheon_rt_handle_event(d3,strlen(d3),sink,NULL,err,sizeof err)==RT_EV_AUDIO,"older event name also accepted");
  const char *tr="{\"type\":\"response.output_audio_transcript.delta\",\"delta\":\"Hi\"}";
  got=0; CHECK(altheon_rt_handle_event(tr,strlen(tr),sink,NULL,err,sizeof err)==RT_EV_IGNORED && got==0,"transcript events ignored (not played)");
  const char *dn="{\"type\":\"response.done\",\"response\":{\"status\":\"completed\"}}";
  CHECK(altheon_rt_handle_event(dn,strlen(dn),sink,NULL,err,sizeof err)==RT_EV_DONE,"response.done ends the reply");
  const char *fl="{\"type\":\"response.done\",\"response\":{\"status\":\"failed\"}}";
  CHECK(altheon_rt_handle_event(fl,strlen(fl),sink,NULL,err,sizeof err)==RT_EV_ERROR && !strcmp(err,"failed"),"failed response reported");
  const char *er="{\"type\":\"error\",\"error\":{\"message\":\"Invalid API key\"}}";
  CHECK(altheon_rt_handle_event(er,strlen(er),sink,NULL,err,sizeof err)==RT_EV_ERROR && !strcmp(err,"Invalid API key"),"server error message surfaced");
  CHECK(altheon_rt_handle_event("{not json",9,sink,NULL,err,sizeof err)==RT_EV_IGNORED,"garbage frame ignored safely");
  // Length-bounded parse: event followed by junk bytes in the receive buffer
  char buf[128]; snprintf(buf,sizeof buf,"%sGARBAGE",dn);
  CHECK(altheon_rt_handle_event(buf,strlen(dn),sink,NULL,err,sizeof err)==RT_EV_DONE,"parse is bounded by frame length");
  T_SUMMARY("voice");
}
