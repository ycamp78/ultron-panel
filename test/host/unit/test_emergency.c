// Emergency pipeline + region policy + emergency circle, end to end on host.
#include "fakes.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "esp_http_client.h"
#include "driver/uart.h"
static struct { char blob_k[16]; unsigned char d[4096]; size_t n; int used; } BL[8];
esp_err_t nvs_set_blob(nvs_handle_t h,const char*k,const void*v,size_t n){(void)h;int i=0;for(;i<8;i++)if(BL[i].used&&!strcmp(BL[i].blob_k,k))break;if(i==8)for(i=0;i<8&&BL[i].used;i++);strncpy(BL[i].blob_k,k,15);memcpy(BL[i].d,v,n);BL[i].n=n;BL[i].used=1;return 0;}
esp_err_t nvs_get_blob(nvs_handle_t h,const char*k,void*v,size_t*n){(void)h;for(int i=0;i<8;i++)if(BL[i].used&&!strcmp(BL[i].blob_k,k)){memcpy(v,BL[i].d,BL[i].n);*n=BL[i].n;return 0;}return ESP_ERR_NVS_NOT_FOUND;}
// FreeRTOS fakes
static int SEM_GIVEN;
QueueHandle_t xQueueCreate(UBaseType_t a,UBaseType_t b){(void)a;(void)b;return (void*)1;}
BaseType_t xQueueSend(QueueHandle_t q,const void*m,TickType_t t){(void)q;(void)m;(void)t;return pdTRUE;}
BaseType_t xQueueReceive(QueueHandle_t q,void*m,TickType_t t){(void)q;(void)m;(void)t;return pdFALSE;}
BaseType_t xTaskCreate(TaskFunction_t f,const char*n,uint32_t s,void*a,UBaseType_t p,TaskHandle_t*h){(void)f;(void)n;(void)s;(void)a;(void)p;(void)h;return pdPASS;}
void vTaskDelay(TickType_t t){(void)t;}
SemaphoreHandle_t xSemaphoreCreateBinary(void){return (void*)1;}
BaseType_t xSemaphoreGive(SemaphoreHandle_t s){(void)s;SEM_GIVEN=1;return pdTRUE;}
BaseType_t xSemaphoreTake(SemaphoreHandle_t s,TickType_t t){(void)s;(void)t;int g=SEM_GIVEN;SEM_GIVEN=0;return g?pdTRUE:pdFALSE;}
int64_t esp_timer_get_time(void){ static int64_t t=1000000000; return t+=1000; }
// HTTP fake: record relay POSTs
static char POSTS[16][16384]; static char URLS[16][256]; static int NP; static char CUR_URL[256]; static const char *CUR_BODY;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t*c){strncpy(CUR_URL,c->url,255);return (void*)1;}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t h,const char*a,const char*b){(void)h;(void)a;(void)b;return 0;}
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t h,const char*b,int l){(void)h;(void)l;CUR_BODY=b;return 0;}
esp_err_t esp_http_client_perform(esp_http_client_handle_t h){(void)h; if(NP<16){strncpy(URLS[NP],CUR_URL,255);strncpy(POSTS[NP],CUR_BODY?CUR_BODY:"",16383);NP++;} return 0;}
int esp_http_client_get_status_code(esp_http_client_handle_t h){(void)h;return 200;}
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t h){(void)h;return 0;}
// UART fake: record AT commands sent to the cellular modem
static char AT_LOG[2048];
esp_err_t uart_driver_install(int a,int b,int c,int d,void*e,int f){(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;return 0;}
esp_err_t uart_param_config(int a,const uart_config_t*c){(void)a;(void)c;return 0;}
esp_err_t uart_set_pin(int a,int b,int c,int d,int e){(void)a;(void)b;(void)c;(void)d;(void)e;return 0;}
int uart_write_bytes(int a,const void*b,size_t n){(void)a;strncat(AT_LOG,(const char*)b,n);return (int)n;}
int uart_read_bytes(int a,void*b,uint32_t n,TickType_t t){(void)a;(void)b;(void)n;(void)t;return 0;}
static char SPOKEN[4096];
static void speak(const char*t,void*c){(void)c;strncat(SPOKEN,t,sizeof SPOKEN-strlen(SPOKEN)-2);strcat(SPOKEN,"|");}
static int SCRIPT_SPOKEN_INTO_CALL;
static void speak_to_call(const char*t,void*c){(void)t;(void)c;SCRIPT_SPOKEN_INTO_CALL++;}
static char SCREEN[512]; static void on_screen(const char*t,void*c){(void)c;strncpy(SCREEN,t,511);}
#include "../../../components/altheon_emergency/altheon_region.c"
#include "../../../components/altheon_emergency/altheon_responder.c"
#include "../../../components/altheon_emergency/altheon_emergency.c"
#include "../../../components/altheon_emergency/altheon_notifier_cellular.c"
#undef TAG
#include "../../../components/altheon_circle/altheon_circle.c"
static void run_until_idle(void){ for(int i=0;i<200 && S.state!=ST_IDLE;i++) tick(); }
static int posts_to(const char *path){int c=0;for(int i=0;i<NP;i++)if(strstr(URLS[i],path))c++;return c;}
int main(void){
  printf("== Emergency policy + emergency circle tests ==\n");
  // --- region policy
  const char *codes[]={"IT","DE","FR","ES","GB","US","CA","MX","CN","BR","AR","CL","CO","PE","EU"};
  int none=1; for(int i=0;i<15;i++) if(altheon_region_policy(codes[i])->ai_may_call_emergency) none=0;
  CHECK(none,"no region allows Altheon to call emergency services by itself");
  CHECK(!strcmp(altheon_region_policy("us")->numbers.general,"911") && !strcmp(altheon_region_policy("CN")->numbers.medical,"120")
        && !strcmp(altheon_region_policy("BR")->numbers.fire,"193") && !strcmp(altheon_region_policy("IT")->numbers.medical,"118"),"regional numbers (US 911, CN 120, BR 193, IT 118)");
  CHECK(!strcmp(altheon_region_policy("ZZ")->code,"EU"),"unknown country falls back to 112");
  CHECK(altheon_is_emergency_number("112")&&altheon_is_emergency_number("9 1 1")&&altheon_is_emergency_number("+190")&&!altheon_is_emergency_number("+39 333 111 2222"),"emergency-number detector");
  // --- circle members
  altheon_emergency_config_t ec={.region_code="IT",.allow_direct_emergency_dial=true,.hooks={.speak=speak}};
  altheon_emergency_init(&ec);                 // as in main.c: emergency first, then circle
  altheon_circle_config_t cc={.relay_url="https://relay",.token="t",.home_name="Nonna Maria",.address="Via Example 1, Milano",.home_lang="it",.speak=speak};
  altheon_circle_init(&cc);
  CHECK(altheon_circle_add("Police","112","it")==ESP_ERR_INVALID_ARG,"cannot add 112 to the circle");
  CHECK(altheon_circle_add("Bad","abc","en")==ESP_ERR_INVALID_ARG,"invalid phone rejected");
  const char *langs[]={"it","en","el","es","de","fr","pt","ar","zh","ja"};
  int ok=1; for(int i=0;i<10;i++){char nm[16],ph[20];snprintf(nm,16,"M%d",i);snprintf(ph,20,"+3933300000%02d",i);if(altheon_circle_add(nm,ph,langs[i])!=ESP_OK)ok=0;}
  CHECK(ok && altheon_circle_count()==10,"10 people added");
  CHECK(altheon_circle_add("Eleventh","+393330009999","it")==ESP_ERR_NO_MEM,"11th person refused (max 10)");
  CHECK(posts_to("/circle/invite")==10,"each person gets a consent SMS invite");
  CHECK(altheon_circle_start(ALTHEON_EVT_FALL_DETECTED,"")==0,"nobody called before they consent");
  for(int i=0;i<8;i++) altheon_circle_on_consent(altheon_circle_at(i)->phone,true);   // 8 of 10 said YES
  char b[700]; altheon_circle_build_brief(0,ALTHEON_EVT_FALL_DETECTED,"",b,sizeof b);
  CHECK(strstr(b,"Nonna Maria")&&strstr(b,"caduta")&&strstr(b,"118"),"Italian member gets Italian brief with home, event, local number");
  altheon_circle_build_brief(2,ALTHEON_EVT_INTRUDER,"",b,sizeof b);
  CHECK(strstr(b,"άγνωστο")!=NULL,"Greek member gets Greek brief");
  // --- pipeline: fall, nobody cancels
  altheon_notifier_t circle=altheon_make_circle_notifier(); altheon_emergency_add_notifier(&circle);
  static cellular_cfg_t cell={.test_mode=false,.location_text="Via Example 1, Milano",.owner_name="Maria",.speak_to_call=speak_to_call,.show_on_screen=on_screen,.max_call_s=1};
  altheon_notifier_t cn=altheon_make_cellular_notifier(&cell); altheon_emergency_add_notifier(&cn);
  NP=0; AT_LOG[0]=0; SPOKEN[0]=0;
  msg_t m={.kind=MSG_DETECT,.type=ALTHEON_EVT_FALL_DETECTED,.confidence=.95f}; strcpy(m.detail,"in the kitchen"); handle(&m);
  run_until_idle();
  int starts=posts_to("/circle/start");
  CHECK(starts==1,"fall + silence -> emergency circle group call started");
  cJSON *j=NULL; for(int i=0;i<NP;i++) if(strstr(URLS[i],"/circle/start")) j=cJSON_Parse(POSTS[i]);
  CHECK(j && cJSON_GetArraySize(cJSON_GetObjectItem(j,"members"))==8,"only the 8 consented people are dialed, together");
  cJSON_Delete(j);
  CHECK(strstr(AT_LOG,"ATD")==NULL,"Altheon did NOT dial 112/118 by itself (even with legacy auto-dial flag on)");
  CHECK(strstr(SPOKEN,"can't call emergency services by myself")!=NULL,"tells the person it alerted the circle and how to get 112");
  // --- member acknowledges
  NP=0; SPOKEN[0]=0; S.cooldown_until_us=0;
  altheon_circle_on_ack("M0","going");
  CHECK(strstr(SPOKEN,"M0 sta arrivando")!=NULL,"person at home told in Italian: M0 is on the way");
  CHECK(posts_to("/circle/update")==1,"everyone on the call is told too");
  CHECK(altheon_circle_going_count()==1,"going count tracked");
  // --- a person asks for an ambulance -> assisted call
  AT_LOG[0]=0; SCRIPT_SPOKEN_INTO_CALL=0; SCREEN[0]=0;
  msg_t a={.kind=MSG_ASSIST,.service=ALTHEON_SERVICE_MEDICAL}; handle(&a);
  CHECK(strstr(AT_LOG,"ATD118;")!=NULL,"\"call an ambulance\" -> dials 118 (Italy) on speaker");
  CHECK(SCRIPT_SPOKEN_INTO_CALL==0,"Altheon stays silent on the emergency line (person speaks)");
  CHECK(strstr(SCREEN,"Via Example 1")!=NULL,"address shown on screen for the person to read");
  CHECK(!altheon_emergency_human_confirmed(),"confirmation does not linger after the call");
  // --- cellular notifier refuses without a person
  AT_LOG[0]=0; altheon_notify_result_t r=cn.notify(&cn,ALTHEON_EVT_FALL_DETECTED,ALTHEON_SERVICE_MEDICAL,"x");
  CHECK(r==ALTHEON_NOTIFY_FAILED && strstr(AT_LOG,"ATD")==NULL,"dialer refuses any emergency call nobody asked for");
  // --- intruder: circle only, never police
  S.cooldown_until_us=0; NP=0; AT_LOG[0]=0;
  msg_t in={.kind=MSG_DETECT,.type=ALTHEON_EVT_INTRUDER,.confidence=.95f}; handle(&in); run_until_idle();
  CHECK(posts_to("/circle/start")==1 && strstr(AT_LOG,"ATD")==NULL,"intruder -> circle called, police not auto-dialed");
  // --- US region uses 911 for assisted calls
  altheon_emergency_config_t us={.region_code="US",.hooks={.speak=speak}}; altheon_emergency_init(&us);
  altheon_emergency_add_notifier(&cn); AT_LOG[0]=0;
  msg_t a2={.kind=MSG_ASSIST,.service=ALTHEON_SERVICE_POLICE}; handle(&a2);
  CHECK(strstr(AT_LOG,"ATD911;")!=NULL,"US: assisted call goes to 911");
  // --- circle call modes
  CHECK(altheon_circle_get_mode()==CIRCLE_MODE_CONFERENCE,"default mode: one group conference");
  CHECK(altheon_circle_mode_from_str("use WhatsApp")==CIRCLE_MODE_WHATSAPP && altheon_circle_mode_from_str("Zoom please")==CIRCLE_MODE_ZOOM
        && altheon_circle_mode_from_str("call them privately one by one")==CIRCLE_MODE_INDIVIDUAL && altheon_circle_mode_from_str("all together")==CIRCLE_MODE_CONFERENCE
        && altheon_circle_mode_from_str("telegram")==CIRCLE_MODE_MAX,"spoken mode names understood");
  CHECK(altheon_circle_set_mode(CIRCLE_MODE_MAX)==ESP_ERR_INVALID_ARG,"invalid mode rejected");
  altheon_circle_set_mode(CIRCLE_MODE_INDIVIDUAL);
  altheon_circle_init(&cc);
  CHECK(altheon_circle_get_mode()==CIRCLE_MODE_INDIVIDUAL,"mode survives reboot");
  NP=0; altheon_circle_start(ALTHEON_EVT_FALL_DETECTED,"in the kitchen");
  j=NULL; for(int i=0;i<NP;i++) if(strstr(URLS[i],"/circle/start")) j=cJSON_Parse(POSTS[i]);
  CHECK(j && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(j,"mode")),"individual"),"alert carries the chosen mode");
  CHECK(j && strstr(cJSON_GetStringValue(cJSON_GetObjectItem(j,"context")),"Via Example 1")&&strstr(cJSON_GetStringValue(cJSON_GetObjectItem(j,"context")),"kitchen"),"alert carries shared facts for the private AI");
  CHECK(j && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(j,"emergency_number")),"911"),"local number for members (US region active)");
  cJSON_Delete(j);
  T_SUMMARY("emergency");
}
