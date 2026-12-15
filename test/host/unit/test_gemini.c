// Gemini: requests, replies in awkward pieces, fallbacks, messages for the screen,
// and a whole conversation turn with a tool call through altheon_agent.
#include "fakes.h"
#include "esp_http_client.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
void *heap_caps_realloc(void *p,size_t n,uint32_t c){(void)c;return realloc(p,n);}
static int64_t CLOCK; int64_t esp_timer_get_time(void){return CLOCK;}
SemaphoreHandle_t xSemaphoreCreateMutex(void){return (void*)1;} BaseType_t xSemaphoreTake(SemaphoreHandle_t s,TickType_t t){(void)s;(void)t;return 1;} BaseType_t xSemaphoreGive(SemaphoreHandle_t s){(void)s;return 1;}
static int WAITED; void vTaskDelay(TickType_t t){WAITED+=t;}
static struct { int st; const char *body; } R[8]; static int RN, RI, OPENED, PIECE=7; static char URL[8][200], HDR[200]; static char *SENT[8]; static size_t SN; static int DECL; static size_t OFF;
static void reset(void){ for(int i=0;i<8;i++){free(SENT[i]);SENT[i]=NULL;URL[i][0]=0;} RN=0; RI=-1; HDR[0]=0; }
static void reply(int st,const char*b){ R[RN].st=st; R[RN++].body=b; }
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t*c){ (void)c; OPENED++; return (void*)1; }
esp_err_t esp_http_client_set_url(esp_http_client_handle_t h,const char*u){ (void)h; RI++; strcpy(URL[RI],u); SENT[RI]=calloc(1,400000); SN=0; OFF=0; return 0; }
esp_err_t esp_http_client_set_method(esp_http_client_handle_t h,esp_http_client_method_t m){(void)h;(void)m;return 0;}
esp_err_t esp_http_client_delete_header(esp_http_client_handle_t h,const char*k){(void)h;(void)k;return 0;}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t h){(void)h;return RI<RN&&OFF==strlen(R[RI].body);}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t h,const char*a,const char*b){(void)h; if(strcmp(a,"Content-Type")) snprintf(HDR,sizeof HDR,"%s: %s",a,b); return 0;}
esp_err_t esp_http_client_open(esp_http_client_handle_t h,int l){(void)h;DECL=l;return RI<RN&&R[RI].st<0?-1:0;}
int esp_http_client_write(esp_http_client_handle_t h,const char*b,int l){(void)h; if(l>1000) l=1000; memcpy(SENT[RI]+SN,b,l); SN+=l; return l;}   // short writes
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t h){(void)h;return 0;}
int esp_http_client_get_status_code(esp_http_client_handle_t h){(void)h;return RI<RN?R[RI].st:500;}
int esp_http_client_read(esp_http_client_handle_t h,char*b,int l){(void)h; if(RI>=RN) return 0; size_t left=strlen(R[RI].body)-OFF; int n=left<(size_t)PIECE?(int)left:PIECE; if(n>l)n=l; memcpy(b,R[RI].body+OFF,n); OFF+=n; return n;}
esp_err_t esp_http_client_close(esp_http_client_handle_t h){(void)h;return 0;} esp_err_t esp_http_client_cleanup(esp_http_client_handle_t h){(void)h;return 0;}
#include "../../../components/altheon_gemini/altheon_gemini.c"
#undef TAG
#include "../../../components/altheon_agent/altheon_agent.c"
static char SAID[100]; static void problem(const char*m,void*c){(void)c;snprintf(SAID,sizeof SAID,"%s",m);}
static uint8_t PCM[64]; static size_t PN; static int ODD; static void sink(uint8_t*p,size_t n,void*c){(void)c; if(n&1)ODD++; if(PN+n<=sizeof PCM) memcpy(PCM+PN,p,n); PN+=n;}
static char SPOKE[100]; static void speak(const char*t,void*c){(void)c;snprintf(SPOKE,sizeof SPOKE,"%s",t);}
static char ARGS[80]; static int tool(const char*a,char*o,size_t n,void*u){(void)u;snprintf(ARGS,sizeof ARGS,"%s",a);snprintf(o,n,"{\"ok\":true}");return 0;}
static const char*sys(void*c){(void)c;return "You are Altheon";}
#define BUSY "{\"error\":{\"code\":503,\"message\":\"overloaded\"}}"
int main(void){
  printf("== Gemini ==\n"); char t[200],l[8]; uint8_t pcm[101*2]; for(int i=0;i<202;i++)pcm[i]=i;
  altheon_gemini_init("",problem,NULL); reset();
  CHECK(altheon_gemini_speak("hi","Kore","",sink,NULL)!=ESP_OK && strstr(SAID,"Add your Gemini key") && RI==-1,"no key: says so, sends nothing");
  altheon_gemini_init("AIzaTESTKEY",problem,NULL);
  // hearing
  reset(); reply(200,"{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\"```json\\n{\\\"language\\\":\\\"it-IT\\\",\\\"text\\\":\\\"Ciao Altheon, com'è il tempo?\\\"}\\n```\"}}]}");
  CHECK(altheon_gemini_hear(pcm,202,24000,"",t,sizeof t,l,sizeof l)==ESP_OK && !strcmp(t,"Ciao Altheon, com'è il tempo?") && !strcmp(l,"it"),"speech -> text + language");
  CHECK((int)strlen(SENT[0])==DECL,"declared length matches what is sent");
  cJSON *j=cJSON_Parse(SENT[0]); const cJSON *c=cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(j,"messages"),0),"content");
  const char *d=cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetArrayItem(c,1),"input_audio"),"data"));
  CHECK(d && !strncmp(d,"UklG",4) && strlen(d)==(246+2)/3*4,"request is valid JSON with the recording as WAV"); cJSON_Delete(j);
  CHECK(strstr(URL[0],"/v1beta/openai/chat/completions") && !strcmp(HDR,"Authorization: Bearer AIzaTESTKEY"),"Google's address and key");
  reset(); reply(503,BUSY); reply(200,"{\"choices\":[{\"message\":{\"content\":\"{\\\"language\\\":\\\"\\\",\\\"text\\\":\\\"\\\"}\"}}]}");
  CHECK(altheon_gemini_hear(pcm,202,24000,"it",t,sizeof t,l,sizeof l)==ESP_OK && !t[0] && strstr(SENT[1],ALTHEON_GEMINI_HEAR_2),"busy -> second model; silence -> empty text");
  reset(); reply(400,"[{\"error\":{\"code\":400,\"message\":\"API key not valid. Please pass a valid API key.\"}}]"); SAID[0]=0;
  CHECK(altheon_gemini_hear(pcm,202,24000,"",t,sizeof t,l,sizeof l)!=ESP_OK && RI==0 && strstr(SAID,"did not accept the key"),"wrong key: clear message, no pointless retry");
  // speaking
  const char *sse="event: interaction.created\r\ndata: {\"interaction\":{\"id\":\"x\"},\"event_type\":\"interaction.created\"}\r\n\r\n"
   "data: {\"index\":0,\"delta\":{\"type\":\"thought_signature\",\"signature\":\"AAAA\"},\"event_type\":\"step.delta\"}\n\n"
   "data: {\"index\":1,\"delta\":{\"type\":\"audio\",\"mime_type\":\"audio/l16\",\"data\":\"AQID\"},\"event_type\":\"step.delta\"}\n\n"
   "data: {\"index\":1,\"delta\":{\"type\":\"audio\",\"data\":\"BAUGBwg=\"},\"event_type\":\"step.delta\"}\n\ndata: [DONE]";
  for(PIECE=1;PIECE<40;PIECE+=19){ reset(); PN=0; ODD=0; reply(200,sse);
   CHECK(altheon_gemini_speak("Say \"ciao\"\n","algenib","dry, calm",sink,NULL)==ESP_OK && PN==8 && !ODD && PCM[0]==1&&PCM[2]==3&&PCM[3]==4&&PCM[7]==8,"streamed voice: pieces joined, whole samples only"); }
  PIECE=7; j=cJSON_Parse(SENT[0]);
  CHECK(j && cJSON_IsTrue(cJSON_GetObjectItem(j,"stream")) && strstr(SENT[0],"\"voice\":\"Algenib\"") && strstr(SENT[0],"\"style\":\"dry, calm\"") && strstr(SENT[0],"\"store\":false"),"voice, style, streaming, not stored by Google"); cJSON_Delete(j);
  CHECK(strstr(URL[0],"/v1beta/interactions") && !strcmp(HDR,"x-goog-api-key: AIzaTESTKEY"),"speech address and key");
  reset(); PN=0; char wav[200]="{\"steps\":[{\"type\":\"model_output\",\"content\":[{\"type\":\"audio\",\"data\":\""; { uint8_t w[48]; wav_header(w,4,24000); w[44]=9;w[45]=8;w[46]=7;w[47]=6; size_t k=strlen(wav); k+=b64_enc(w,48,wav+k); strcpy(wav+k,"\"}]}]}"); } reply(200,wav);
  CHECK(altheon_gemini_speak("x","Kore","",sink,NULL)==ESP_OK && PN==4 && PCM[0]==9 && PCM[3]==6,"a WAV reply plays without its header");
  reset(); PN=0; reply(400,"{\"error\":{\"message\":\"Unknown field\"}}"); reply(400,"{}"); reply(200,"data: {\"candidates\":[{\"content\":{\"parts\":[{\"inlineData\":{\"mimeType\":\"audio/L16;rate=24000\",\"data\":\"AQIDBA==\"}}]}}]}\n\n");
  CHECK(altheon_gemini_speak("x","cedar","",sink,NULL)==ESP_OK && PN==4 && strstr(URL[2],":streamGenerateContent?alt=sse") && strstr(SENT[2],"\"voiceName\":\"Charon\""),"older speech method as backup; unknown voice -> Charon");
  reset(); for(int i=0;i<4;i++) reply(429,"{}"); altheon_gemini_speak("x","Kore","",sink,NULL); CHECK(strstr(SAID,"usage limit"),"limit reached: says so");
  reset(); CLOCK+=100000000; reply(-1,""); altheon_gemini_speak("x","Kore","",sink,NULL); CHECK(strstr(SAID,"can't reach Gemini") && RI==0,"no connection: says so at once");
  int longest=0; int sts[]={-1,400,401,404,429,503}; for(int i=0;i<6;i++){int n=strlen(altheon_gemini_problem(sts[i],"")); if(n>longest)longest=n;} CHECK(longest<=95,"messages fit the screen");
  // one connection for a whole conversation
  reset(); CLOCK+=100000000; OPENED=0; for(int i=0;i<4;i++) reply(200,"data: {\"delta\":{\"type\":\"audio\",\"data\":\"AQIDBA==\"},\"event_type\":\"step.delta\"}\n\n");
  altheon_gemini_warm(); altheon_gemini_speak("a","Kore","",sink,NULL); altheon_gemini_speak("b","Kore","",sink,NULL);
  CHECK(OPENED==1 && strstr(URL[0],"/models?pageSize=1"),"connected ahead of time, then the same connection is used again");
  reset(); reply(-1,""); reply(200,"data: {\"delta\":{\"type\":\"audio\",\"data\":\"AQIDBA==\"},\"event_type\":\"step.delta\"}\n\n"); PN=0;
  CHECK(altheon_gemini_speak("c","Kore","",sink,NULL)==ESP_OK && PN==4 && OPENED==2,"a connection Google has closed is reopened without bothering the user");
  CLOCK+=60000000; reset(); reply(200,"{}"); altheon_gemini_warm(); CHECK(OPENED==3,"too old: a new one");
  // a whole turn with a tool
  altheon_agent_config_t ac={.system_prompt=sys,.speak=speak}; altheon_agent_init(&ac);
  altheon_tool_t tl={.name="set_volume",.description="v",.params_schema="{\"type\":\"object\",\"properties\":{\"level\":{\"type\":\"integer\"}}}",.run=tool}; altheon_agent_register_tool(&tl);
  reset(); reply(200,"{\"choices\":[{\"message\":{\"role\":\"assistant\",\"tool_calls\":[{\"id\":\"c1\",\"type\":\"function\",\"extra_content\":{\"google\":{\"thought_signature\":\"SIG123\"}},\"function\":{\"name\":\"set_volume\",\"arguments\":\"{\\\"level\\\":80}\"}}]}}]}");
  reply(200,"{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\"Done.\"}}]}");
  CHECK(altheon_agent_submit_utterance("volume 80")==ESP_OK && !strcmp(ARGS,"{\"level\":80}") && !strcmp(SPOKE,"Done."),"tool called, then the answer is spoken");
  CHECK(strstr(SENT[1],"SIG123") && strstr(SENT[1],"\"tool_call_id\":\"c1\"") && strstr(SENT[0],ALTHEON_GEMINI_CHAT),"Gemini's thought signature is sent back with the tool result");
  int before=A.n_hist; reset(); WAITED=0; for(int i=0;i<4;i++) reply(503,BUSY);
  CHECK(altheon_agent_submit_utterance("hello")!=ESP_OK && A.n_hist==before && strstr(SAID,"busy") && strstr(SAID,"(think 503)") && RI==3 && WAITED==6000 && strstr(SENT[2],"gemini-3.6-flash") && !strstr(SENT[3],"reasoning_effort"),"busy: four tries with pauses over three models; failed turn: told to the user and forgotten");
  for(int i=0;i<40;i++){ reset(); reply(200,"{\"choices\":[{\"message\":{\"tool_calls\":[{\"id\":\"c\",\"function\":{\"name\":\"set_volume\",\"arguments\":\"{}\"}}]}}]}"); reply(200,"{\"choices\":[{\"message\":{\"content\":\"ok\"}}]}"); altheon_agent_submit_utterance("again"); if(strcmp(A.hist[0].role,"user")){before=-1;break;} }
  CHECK(before>=0,"long chats: the history always starts with the user");
  altheon_agent_reset(); reset();
  T_SUMMARY("gemini");
}
