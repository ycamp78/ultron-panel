#include "fakes.h"
#include "cJSON.h"
#include "ultron_persona.h"
#include "ultron_net.h"
#include "../../../components/ultron_persona/ultron_persona.c"
static int FREESPOT_EN=-1; void ultron_freespot_set_enabled(bool e){ FREESPOT_EN=e; }
#include "extracted_tools.inc"
static char out[256];
#define RUN(fn,args) (out[0]=0, fn(args,out,sizeof out,NULL), out)
int main(void){
  printf("== Voice tool tests (code extracted from main/ultron_main.c) ==\n");
  ultron_persona_config_t cfg={0}; ultron_persona_init(&cfg);
  const char *ps[]={"ultron","buddy","bob","faye","maya","cassie"};
  for(int i=0;i<6;i++){ char a[64],m[64]; snprintf(a,64,"{\"persona\":\"%s\"}",ps[i]); RUN(tool_switch_persona,a);
    snprintf(m,64,"\"switch to %s\" -> active persona %d",ps[i],i); CHECK(ultron_persona_active()==(ultron_persona_id_t)i && strstr(out,"\"ok\":true"),m); }
  RUN(tool_switch_persona,"{\"persona\":\"MAYA\"}"); CHECK(ultron_persona_active()==ULTRON_PERSONA_MAYA,"case-insensitive (MAYA)");
  RUN(tool_switch_persona,"{\"persona\":\"jerome\"}"); CHECK(strstr(out,"unknown persona")!=NULL,"old name 'jerome' no longer accepted");
  RUN(tool_switch_persona,"{\"persona\":\"vera\"}"); CHECK(strstr(out,"unknown persona")!=NULL,"old name 'vera' no longer accepted");
  RUN(tool_switch_persona,"{}"); CHECK(strstr(out,"error")!=NULL,"missing persona -> error, no crash");
  RUN(tool_switch_language,"{\"language\":\"Italian\"}"); CHECK(ultron_persona_active_lang()==ULTRON_LANG_IT && !ultron_persona_auto_language(),"\"always speak Italian\" locks Italian");
  RUN(tool_switch_language,"{\"language\":\"italiano\"}"); CHECK(ultron_persona_active_lang()==ULTRON_LANG_IT,"native name 'italiano' accepted");
  RUN(tool_switch_language,"{\"language\":\"français\"}"); CHECK(ultron_persona_active_lang()==ULTRON_LANG_FR,"UTF-8 name 'français' accepted");
  RUN(tool_switch_language,"{\"language\":\"el\"}"); CHECK(ultron_persona_active_lang()==ULTRON_LANG_EL,"ISO code 'el' -> Greek");
  RUN(tool_switch_language,"{\"language\":\"auto\"}"); CHECK(ultron_persona_auto_language() && strstr(out,"automatic"),"\"auto\" -> back to automatic language");
  RUN(tool_switch_language,"{\"language\":\"klingon\"}"); CHECK(strstr(out,"unknown language")!=NULL,"unknown language -> clean error");
  RUN(tool_set_freespot,"{\"enabled\":false}"); CHECK(FREESPOT_EN==0 && strstr(out,"disabled"),"\"disable free hotspot\" works (lambda bug fixed)");
  RUN(tool_set_freespot,"{\"enabled\":true}"); CHECK(FREESPOT_EN==1,"\"enable free hotspot\" works");
  T_SUMMARY("tools");
}
