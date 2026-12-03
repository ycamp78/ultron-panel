#include "fakes.h"
#include "cJSON.h"
#include <assert.h>
// blob NVS on top of the fakes' string store
static struct { char k[16]; unsigned char d[2048]; size_t n; int used; } BL[16];
esp_err_t nvs_set_blob(nvs_handle_t h,const char*k,const void*v,size_t n){(void)h; int i=0; for(;i<16;i++) if(BL[i].used&&!strcmp(BL[i].k,k)) break; if(i==16) for(i=0;i<16&&BL[i].used;i++); if(i==16||n>2048) return ESP_ERR_NO_MEM; strncpy(BL[i].k,k,15); memcpy(BL[i].d,v,n); BL[i].n=n; BL[i].used=1; return ESP_OK;}
esp_err_t nvs_get_blob(nvs_handle_t h,const char*k,void*v,size_t*n){(void)h; for(int i=0;i<16;i++) if(BL[i].used&&!strcmp(BL[i].k,k)){ if(*n<BL[i].n) return ESP_ERR_INVALID_SIZE; memcpy(v,BL[i].d,BL[i].n); *n=BL[i].n; return ESP_OK;} return ESP_ERR_NVS_NOT_FOUND;}
// erase_key in fakes only touches strings; override behaviour for blobs
#define nvs_erase_key nvs_erase_key_blob
esp_err_t nvs_erase_key_blob(nvs_handle_t h,const char*k){(void)h; for(int i=0;i<16;i++) if(BL[i].used&&!strcmp(BL[i].k,k)) BL[i].used=0; return ESP_OK;}
#include "esp_http_client.h"
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t*c){(void)c;return NULL;}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t h,const char*a,const char*b){(void)h;(void)a;(void)b;return 0;}
esp_err_t esp_http_client_open(esp_http_client_handle_t h,int l){(void)h;(void)l;return -1;}
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t h){(void)h;return 0;}
int esp_http_client_read_response(esp_http_client_handle_t h,char*b,int l){(void)h;(void)b;(void)l;return 0;}
int esp_http_client_get_status_code(esp_http_client_handle_t h){(void)h;return 0;}
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t h){(void)h;return 0;}
#include "../../../components/altheon_career/altheon_career.c"
int main(void){
  printf("== Career assistant tests ==\n");
  altheon_career_config_t c={.jobs_url="https://relay.example/jobs",.token="t"}; altheon_career_init(&c);
  altheon_career_profile_t p;
  CHECK(altheon_career_get_profile("marco",&p)==ESP_ERR_NOT_FOUND,"no profile before user speaks");
  CHECK(altheon_career_update_profile("marco","{\"title\":\"Logistics coordinator\",\"years\":8,\"skills\":\"SAP, team lead, forklift licence\",\"location\":\"Milan\"}")==ESP_OK,"save first facts");
  CHECK(altheon_career_update_profile("marco","{\"languages\":\"Italian (native), English (B2)\",\"target_role\":\"Warehouse manager\"}")==ESP_OK,"add more facts later");
  altheon_career_get_profile("marco",&p);
  CHECK(!strcmp(p.title,"Logistics coordinator")&&p.years==8&&!strcmp(p.target_role,"Warehouse manager"),"facts merge, earlier ones kept");
  CHECK(altheon_career_update_profile("giulia","{\"title\":\"UX designer\"}")==ESP_OK && (altheon_career_get_profile("marco",&p),!strcmp(p.title,"Logistics coordinator")),"profiles are per person");
  altheon_career_update_profile("marco","{\"years\":999}"); altheon_career_get_profile("marco",&p);
  CHECK(p.years==60,"absurd years clamped");
  char big[900]; memset(big,'x',899); big[899]=0; char js[1000]; snprintf(js,sizeof js,"{\"skills\":\"%s\"}",big);
  altheon_career_update_profile("marco",js); altheon_career_get_profile("marco",&p);
  CHECK(strlen(p.skills)==sizeof p.skills-1,"over-long field truncated safely");
  altheon_career_update_profile("marco","{\"skills\":\"SAP, \\\"lean\\\" methods\\nteam lead\"}");
  char out[700]; altheon_career_profile_json("marco",out,sizeof out);
  cJSON *j=cJSON_Parse(out); CHECK(j && strstr(cJSON_GetStringValue(cJSON_GetObjectItem(j,"skills")),"\"lean\""),"profile JSON escapes quotes/newlines and parses");
  cJSON_Delete(j);
  char tiny[120]; altheon_career_update_profile("marco",js); altheon_career_profile_json("marco",tiny,sizeof tiny);
  j=cJSON_Parse(tiny); CHECK(j!=NULL,"profile JSON still valid when buffer is small"); cJSON_Delete(j);
  altheon_career_profile_json("nobody",out,sizeof out); CHECK(!strcmp(out,"{\"profile\":null}"),"unknown person -> profile null");
  char url[256]; altheon_career_build_query("https://r/jobs","magazziniere & carrellista","Milano Città","it",url,sizeof url);
  CHECK(!strcmp(url,"https://r/jobs?what=magazziniere%20%26%20carrellista&where=Milano%20Citt%C3%A0&lang=it"),"search URL is properly encoded (UTF-8, &)");
  CHECK(altheon_career_build_query("https://r/jobs","x","y","it",url,10)==-1,"URL overflow detected");
  const char *resp="{\"results\":[{\"title\":\"Warehouse manager\",\"company\":\"Logis SpA\",\"location\":\"Milano\",\"salary\":\"\\u20ac38k\",\"url\":\"https://x/1\"},{\"company\":\"no title\"},{\"title\":\"Shift lead\",\"company\":\"FreshCo\",\"location\":\"Bergamo\"},{\"title\":\"A\"},{\"title\":\"B\"},{\"title\":\"C\"},{\"title\":\"D\"}]}";
  altheon_job_t jobs[ALTHEON_CAREER_MAX_JOBS]; int n=altheon_career_parse_jobs(resp,jobs,ALTHEON_CAREER_MAX_JOBS);
  CHECK(n==5,"keeps at most 5 listings, skips ones without a title");
  CHECK(!strcmp(jobs[0].title,"Warehouse manager")&&!strcmp(jobs[0].salary,"€38k"),"listing fields parsed (incl. € escape)");
  CHECK(!strcmp(jobs[1].title,"Shift lead")&&jobs[1].salary[0]==0,"missing salary -> empty, no crash");
  CHECK(altheon_career_parse_jobs("not json",jobs,5)==0 && altheon_career_parse_jobs("{\"results\":5}",jobs,5)==0,"garbage reply -> 0 jobs");
  CHECK(altheon_career_find_jobs("x","y","en",jobs,5)==-1,"offline -> -1 (agent says search unavailable)");
  const char *cv=altheon_career_writing_rules("cv"), *cl=altheon_career_writing_rules("cover_letter");
  CHECK(strstr(cv,"Never invent")&&strstr(cv,"language the user is speaking"),"CV rules: no invented facts, user's language");
  CHECK(strstr(cl,"Never send it to the employer or apply"),"letter rules: never applies for the user");
  CHECK(!strchr(cv,'"')&&!strchr(cl,'"'),"rules safe to embed in JSON");
  altheon_career_forget("marco");
  CHECK(altheon_career_get_profile("marco",&p)==ESP_ERR_NOT_FOUND,"\"delete my CV data\" erases it");
  T_SUMMARY("career");
}
