#include "fakes.h"
#include "esp_wifi.h"
#include "esp_http_client.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
// ---- fakes for Wi-Fi / tasks / HTTP ----
static char WIFI_TARGET[33]; static int CONNECTS, DISCONNECTS, FREESPOT_TASKS; static int64_t NOW_US;
esp_event_base_t WIFI_EVENT="WIFI_EVENT", IP_EVENT="IP_EVENT";
esp_err_t esp_wifi_set_config(wifi_interface_t i, wifi_config_t *c){ (void)i; strncpy(WIFI_TARGET,(char*)c->sta.ssid,32); return ESP_OK; }
esp_err_t esp_wifi_connect(void){ CONNECTS++; return ESP_OK; }
esp_err_t esp_wifi_disconnect(void){ DISCONNECTS++; return ESP_OK; }
esp_err_t esp_wifi_init(const wifi_init_config_t*c){(void)c;return 0;} esp_err_t esp_wifi_set_mode(wifi_mode_t m){(void)m;return 0;}
esp_err_t esp_wifi_set_ps(wifi_ps_type_t p){(void)p;return 0;}
esp_err_t esp_wifi_start(void){return 0;} esp_err_t esp_wifi_stop(void){return 0;}
esp_err_t esp_wifi_get_config(wifi_interface_t i,wifi_config_t*c){(void)i;(void)c;return 0;}
esp_err_t esp_wifi_scan_start(const wifi_scan_config_t*c,bool b){(void)c;(void)b;return 0;}
esp_err_t esp_wifi_scan_get_ap_num(uint16_t*n){*n=0;return 0;} static wifi_ap_record_t AIR[8]; static int AIR_N;
esp_err_t esp_wifi_scan_get_ap_records(uint16_t*n,wifi_ap_record_t*r){int k=AIR_N<*n?AIR_N:*n;memcpy(r,AIR,k*sizeof*r);*n=k;return 0;}
#include "esp_dpp.h"
static esp_supp_dpp_event_cb_t DPP_CB; static int DPP_ON;
esp_err_t esp_supp_dpp_init(esp_supp_dpp_event_cb_t c){DPP_CB=c;return 0;} esp_err_t esp_supp_dpp_deinit(void){DPP_ON=0;return 0;}
esp_err_t esp_supp_dpp_bootstrap_gen(const char*a,esp_supp_dpp_bootstrap_t b,const char*c,const char*d){(void)a;(void)b;(void)c;(void)d;DPP_CB(ESP_SUPP_DPP_URI_READY,"DPP:test;;");return 0;}
esp_err_t esp_supp_dpp_start_listen(void){DPP_ON++;return 0;} esp_err_t esp_supp_dpp_stop_listen(void){return 0;}
QueueHandle_t xQueueCreate(UBaseType_t a,UBaseType_t b){(void)a;(void)b;return NULL;}   // no worker: jobs run at once
BaseType_t xQueueSend(QueueHandle_t q,const void*p,TickType_t t){(void)q;(void)p;(void)t;return 0;} BaseType_t xQueueReceive(QueueHandle_t q,void*p,TickType_t t){(void)q;(void)p;(void)t;return 0;}
SemaphoreHandle_t xSemaphoreCreateMutex(void){return NULL;} BaseType_t xSemaphoreTake(SemaphoreHandle_t s,TickType_t t){(void)s;(void)t;return 1;} BaseType_t xSemaphoreGive(SemaphoreHandle_t s){(void)s;return 1;}
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t*r){(void)r;return -1;}
esp_err_t esp_netif_init(void){return 0;} esp_netif_t *esp_netif_create_default_wifi_sta(void){return 0;} esp_netif_t *esp_netif_create_default_wifi_ap(void){return 0;}
esp_err_t esp_event_loop_create_default(void){return 0;}
esp_err_t esp_event_handler_instance_register(esp_event_base_t b,int32_t i,esp_event_handler_t h,void*a,void*o){(void)b;(void)i;(void)h;(void)a;(void)o;return 0;}
esp_err_t esp_event_handler_register(esp_event_base_t b,int32_t i,esp_event_handler_t h,void*a){(void)b;(void)i;(void)h;(void)a;return 0;}
int64_t esp_timer_get_time(void){ return NOW_US; }
BaseType_t xTaskCreate(TaskFunction_t f,const char*n,uint32_t s,void*a,UBaseType_t p,TaskHandle_t*h){(void)f;(void)s;(void)a;(void)p;(void)h; if(!strcmp(n,"freespot")) FREESPOT_TASKS++; return pdPASS;}
void vTaskDelay(TickType_t t){(void)t;} void vTaskDelete(TaskHandle_t t){(void)t;}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t*c){(void)c;return NULL;}
esp_err_t esp_http_client_perform(esp_http_client_handle_t h){(void)h;return -1;} esp_err_t esp_http_client_cleanup(esp_http_client_handle_t h){(void)h;return 0;}
int esp_http_client_get_status_code(esp_http_client_handle_t h){(void)h;return 0;}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t h,const char*a,const char*b){(void)h;(void)a;(void)b;return 0;}
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t h,const char*a,int b){(void)h;(void)a;(void)b;return 0;}
int esp_http_client_read_response(esp_http_client_handle_t h,char*b,int l){(void)h;(void)b;(void)l;return 0;}
esp_err_t esp_http_client_open(esp_http_client_handle_t h,int l){(void)h;(void)l;return -1;}
int esp_http_client_write(esp_http_client_handle_t h,const char*b,int l){(void)h;(void)b;return l;}
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t h){(void)h;return 0;}
esp_err_t httpd_start(httpd_handle_t*h,const httpd_config_t*c){(void)h;(void)c;return 0;} esp_err_t httpd_stop(httpd_handle_t h){(void)h;return 0;}
esp_err_t httpd_register_uri_handler(httpd_handle_t h,const httpd_uri_t*u){(void)h;(void)u;return 0;}
static const char *REQ_BODY; static size_t REQ_OFF; static int RESTARTS; static char FORM_SEEN[3072];
int httpd_req_recv(httpd_req_t*r,char*b,size_t l){(void)r; if(!REQ_BODY) return 0; size_t left=strlen(REQ_BODY)-REQ_OFF; size_t n=left<l?left:l; if(n>300) n=300; memcpy(b,REQ_BODY+REQ_OFF,n); REQ_OFF+=n; return (int)n;}
void esp_restart(void){ RESTARTS++; }
static void seen_form(const char *b, void *c){ (void)c; strncpy(FORM_SEEN,b,sizeof FORM_SEEN-1); }
static char SENT[8000];
esp_err_t httpd_resp_send(httpd_req_t*r,const char*b,ssize_t l){(void)r;(void)l;strncpy(SENT,b,sizeof SENT-1);return 0;}
esp_err_t httpd_resp_set_type(httpd_req_t*r,const char*t){(void)r;(void)t;return 0;}
esp_err_t httpd_resp_set_status(httpd_req_t*r,const char*t){(void)r;(void)t;return 0;}
esp_err_t httpd_resp_set_hdr(httpd_req_t*r,const char*a,const char*b){(void)r;(void)a;(void)b;return 0;}
int esp_http_client_read(esp_http_client_handle_t h,char*b,int l){(void)h;(void)b;(void)l;return 0;}
esp_err_t esp_http_client_close(esp_http_client_handle_t h){(void)h;return 0;}
esp_err_t nvs_flash_erase(void){return 0;}
bool altheon_freespot_try(void){ return false; }
static int PHONES; esp_err_t esp_wifi_ap_get_sta_list(wifi_sta_list_t *l){ l->num=PHONES; return 0; }
#include "../../../components/altheon_net/altheon_net.c"
// helpers to drive events
static void ev_disconnect(void){ on_wifi(NULL,WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,NULL); }
static void ev_got_ip(void){ ip_event_got_ip_t e={0}; on_wifi(NULL,IP_EVENT,IP_EVENT_STA_GOT_IP,&e); }
static void ev_start(void){ on_wifi(NULL,WIFI_EVENT,WIFI_EVENT_STA_START,NULL); }
static void air(const char*s,int rssi,int auth){ wifi_ap_record_t*r=&AIR[AIR_N++]; memset(r,0,sizeof*r); strcpy((char*)r->ssid,s); r->rssi=rssi; r->authmode=auth; }
static altheon_net_ap_t GOT[ALTHEON_NET_SCAN_MAX]; static int GOT_N; static int RES=-1; static char QR[40];
static void got(const altheon_net_ap_t*a,int n,void*c){(void)c;GOT_N=n;if(n>0)memcpy(GOT,a,n*sizeof*a);}
static void res(altheon_net_join_result_t r,const char*s,void*c){(void)s;(void)c;RES=r;}
static void qr(const char*t,void*c){(void)c;snprintf(QR,sizeof QR,"%s",t?t:"");}
static void ev_fail(int why){ wifi_event_sta_disconnected_t d={.reason=why}; on_wifi(NULL,WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,&d); }
const char *esp_err_to_name(esp_err_t e){(void)e;return "error";}
int main(void){
  printf("== Network (consent-based auto-switch) tests ==\n");
  altheon_net_config_t c={ .device_id="t" }; altheon_net_init(&c);
  altheon_net_add_network("CarHotspot","p1");          // idx0
  altheon_net_add_network("Office","p2");              // idx1
  altheon_net_add_network("HomeWiFi","p3");            // idx2
  altheon_net_set_priority("CarHotspot",ALTHEON_NET_PRIO_HOTSPOT);
  altheon_net_set_priority("HomeWiFi",ALTHEON_NET_PRIO_HOME);
  ev_start(); ev_got_ip();
  CHECK(!strcmp(altheon_net_current_ssid(),"CarHotspot"),"boots onto first saved network (hotspot)");
  CHECK(N.state==ALTHEON_NET_CAPTIVE||N.state==ALTHEON_NET_ONLINE,"associated after GOT_IP");
  N.state=ALTHEON_NET_ONLINE;
  // 1. Phone arrives at sister's house: new network, known priority 50 (gain 40 > 20)
  altheon_net_on_beacon("SisterWiFi","sispass",ALTHEON_NET_PRIO_KNOWN);
  CHECK(net_find_by_ssid("SisterWiFi")>=0,"sister's network saved after consent beacon");
  CHECK(DISCONNECTS==1,"leaves hotspot to switch");
  ev_disconnect();
  CHECK(!strcmp(WIFI_TARGET,"SisterWiFi"),"joins EXACTLY the network the phone reported");
  ev_got_ip(); N.state=ALTHEON_NET_ONLINE;
  // 2. Hysteresis: Office (50) while on Sister (50) -> stay
  int d=DISCONNECTS; altheon_net_on_beacon("Office","p2",ALTHEON_NET_PRIO_KNOWN);
  CHECK(DISCONNECTS==d,"equal-priority network -> stays put (no flapping)");
  // 3. Going home (100 vs 50) -> switch to Home
  altheon_net_on_beacon("HomeWiFi","p3",ALTHEON_NET_PRIO_HOME); ev_disconnect();
  CHECK(!strcmp(WIFI_TARGET,"HomeWiFi"),"home Wi-Fi beats sister's -> switches home");
  ev_got_ip(); N.state=ALTHEON_NET_ONLINE;
  // 4. Phone on cellular hotspot (10) while home (100) -> stay
  d=DISCONNECTS; altheon_net_on_beacon("CarHotspot","p1",ALTHEON_NET_PRIO_HOTSPOT);
  CHECK(DISCONNECTS==d,"never drops home Wi-Fi for a hotspot");
  // 5. Same network beacon -> nothing
  d=DISCONNECTS; altheon_net_on_beacon("HomeWiFi","p3",ALTHEON_NET_PRIO_HOME);
  CHECK(DISCONNECTS==d,"beacon for current network is a no-op");
  // 6. Offline: any consented network accepted
  ev_disconnect(); N.state=ALTHEON_NET_DOWN; N.current_ssid[0]=0; N.current_priority=0;
  altheon_net_on_beacon("CarHotspot","p1",ALTHEON_NET_PRIO_HOTSPOT);  // offline: connects directly
  CHECK(!strcmp(WIFI_TARGET,"CarHotspot"),"offline -> accepts phone's hotspot");
  // 7. Invalid input
  CHECK(altheon_net_on_beacon("",NULL,50)==ESP_ERR_INVALID_ARG,"empty SSID rejected");
  // 8. Full failed rotation triggers free-hotspot fallback exactly once per rotation
  FREESPOT_TASKS=0; N.try_index=0; int n=net_count();
  for(int i=0;i<n;i++) ev_disconnect();
  CHECK(FREESPOT_TASKS==1,"free-hotspot fallback after one full failed rotation");
  // setup page: a long form (API key etc.) arrives in several chunks
  static char body[2000];
  snprintf(body,sizeof body,"ssid=Casa%%20Rossi&pass=p%%40ss&openai_key=sk-%0400d&relay_url=https%%3A%%2F%%2Frelay.example.com&setup_pass=newpass99",0);
  N.cfg.on_setup_form = seen_form;
  struct { int dummy; } ctx; (void)ctx;
  httpd_req_t rq; memset(&rq,0,sizeof rq); rq.content_len=strlen(body); REQ_BODY=body; REQ_OFF=0;
  int before=net_count(); h_save(&rq);
  CHECK(net_count()==before+1 && net_find_by_ssid("Casa Rossi")>=0,"setup page saves the Wi-Fi (URL-decoded name)");
  CHECK(RESTARTS==1,"panel restarts with the new settings");
  CHECK(strstr(FORM_SEEN,"setup_pass=newpass99")!=NULL && strlen(FORM_SEEN)>450,"whole form, received in several chunks, reaches the settings store");
  // ---- choosing a network ----
  air("Casa",-70,WIFI_AUTH_WPA2_PSK); air("Casa",-50,WIFI_AUTH_WPA2_PSK); air("Bar \"Roma\"",-60,WIFI_AUTH_OPEN);
  air("HomeWiFi",-65,WIFI_AUTH_WPA2_PSK); air("CarHotspot",-40,WIFI_AUTH_WPA2_PSK); air("",-30,WIFI_AUTH_OPEN); air("Corp",-45,WIFI_AUTH_ENTERPRISE);
  altheon_net_scan(got,NULL);
  CHECK(GOT_N==5 && !strcmp(GOT[0].ssid,"CarHotspot") && GOT[0].saved,"scan: one entry per name, strongest first, hidden left out, saved marked");
  memset(&rq,0,sizeof rq); h_scan(&rq);
  CHECK(strstr(SENT,"Bar \\\"Roma\\\"") && !strstr(SENT,"Corp") && SENT[strlen(SENT)-1]==']',"setup page list is valid JSON, company networks left out");
  ev_start(); CHECK(!strcmp(WIFI_TARGET,"HomeWiFi"),"at power-on joins the preferred saved network that is in range");
  altheon_net_hold(true); int cn=CONNECTS; ev_disconnect(); CHECK(CONNECTS==cn,"no automatic reconnecting while the user chooses");
  before=net_count(); altheon_net_join("Casa","wrongpass",res,NULL); ev_fail(WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT);
  CHECK(RES==-1,"first failure is retried once"); ev_fail(WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT);
  CHECK(RES==ALTHEON_JOIN_BAD_PASSWORD && net_find_by_ssid("Casa")<0,"wrong password is reported and not saved");
  RES=-1; altheon_net_join("Casa","right-pass",res,NULL); ev_got_ip();
  CHECK(RES==ALTHEON_JOIN_OK && net_find_by_ssid("Casa")>=0,"right password connects and is saved");
  CHECK(altheon_net_join("Nope",NULL,res,NULL)==ESP_ERR_NOT_FOUND,"saved password asked for an unknown network -> error");
  for(int i=0;i<12;i++){char nm[12];snprintf(nm,sizeof nm,"Hotel%d",i);altheon_net_add_network(nm,"12345678");}
  CHECK(net_count()==MAX_NETS && net_find_by_ssid("Hotel11")>=0 && net_find_by_ssid("Casa")>=0,"full list: new networks replace the least important, home stays");
  RES=-1; altheon_net_share_start(qr,res,NULL); CHECK(!strcmp(QR,"DPP:test;;")&&DPP_ON,"phone sharing shows a QR code and listens");
  DPP_CB(ESP_SUPP_DPP_FAIL,NULL); CHECK(DPP_ON==2,"failed scan: keeps listening");
  wifi_config_t pc; memset(&pc,0,sizeof pc); memcpy(pc.sta.ssid,"AbcdefghijAbcdefghijAbcdefghij32",32); memset(pc.sta.password,'a',64);
  DPP_CB(ESP_SUPP_DPP_CFG_RECVD,&pc); ev_got_ip();
  char fs[33],fp[65]; int fi=net_find_by_ssid("AbcdefghijAbcdefghijAbcdefghij32");
  CHECK(RES==ALTHEON_JOIN_OK && !DPP_ON && fi>=0 && net_get(fi,fs,sizeof fs,fp,sizeof fp) && strlen(fp)==64,"phone's network joined and saved (longest name and key)");
  // ---- a phone joining the setup Wi-Fi is left in peace ----
  altheon_net_hold(false); N.ap_httpd=(httpd_handle_t)1; N.setup_at=0; N.retry_at=0; N.joining=false; N.ip[0]=0; N.started=true;
  cn=CONNECTS; ev_start(); CHECK(CONNECTS==cn+1,"setup page open at power-on: still joins the saved Wi-Fi at once");
  cn=CONNECTS; ev_disconnect(); CHECK(CONNECTS==cn,"setup page open: no hurried retry");
  NOW_US+=16000000LL; retry_tick(); CHECK(CONNECTS==cn+1,"...it tries again after 15 s");
  altheon_net_setup_invite(); cn=CONNECTS; ev_disconnect(); NOW_US+=40000000LL; retry_tick(); CHECK(CONNECTS==cn,"phone invited: radio stays on the setup Wi-Fi");
  PHONES=1; NOW_US+=300000000LL; retry_tick(); CHECK(CONNECTS==cn,"phone on the setup page: never disturbed");
  PHONES=0; retry_tick(); CHECK(CONNECTS==cn+1,"phone gone: looks for its Wi-Fi again");
  ev_got_ip(); CHECK(N.ip[0]!=0,"and connects");
  T_SUMMARY("net");
}
