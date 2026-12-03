#include "fakes.h"
#include "../../../components/ultron_config/ultron_config.c"
int main(void){
  printf("== Settings (NVS) + setup page tests ==\n");
  ultron_config_init();
  CHECK(!ultron_config_ready(),"fresh panel: not ready (no AI key)");
  CHECK(!strcmp(ultron_config_get("region","EU"),"EU"),"missing value -> fallback");
  char m[32]; ultron_config_masked("openai_key",m,sizeof m); CHECK(!strcmp(m,"not set"),"masked shows 'not set'");
  const char *form="ssid=Casa+Rossi&pass=p%40ss%26w0rd&openai_key=sk-proj-ABCDEFGHIJKLMNOPQRSTUVWX1234&ai_base="
                   "&relay_url=https%3A%2F%2Frelay.example.com&device_token=t0k&home_name=Nonna+Maria"
                   "&address=Via+Roma+1%2C+Milano&region=IT&home_lang=it&setup_pass=short&unknown=x";
  int n=ultron_config_apply_form(form);
  CHECK(n==7,"setup page saves the 7 filled settings (ssid/pass left to Wi-Fi, empty/unknown/short skipped)");
  CHECK(ultron_config_ready(),"AI key present -> ready");
  CHECK(!strcmp(ultron_config_get("relay_url",""),"https://relay.example.com"),"URL-encoded relay URL decoded");
  CHECK(!strcmp(ultron_config_get("address",""),"Via Roma 1, Milano"),"address with comma and spaces decoded");
  CHECK(!strcmp(ultron_config_get("setup_pass","ultron1234"),"ultron1234"),"setup password under 8 chars refused");
  CHECK(!strcmp(ultron_config_get("ai_base","https://api.openai.com/v1"),"https://api.openai.com/v1"),"empty field keeps default");
  ultron_config_masked("openai_key",m,sizeof m); CHECK(strstr(m,"sk-")&&strstr(m,"1234")&&!strstr(m,"ABCDEF"),"key is masked in logs");
  ultron_config_init();
  CHECK(!strcmp(ultron_config_get("home_name",""),"Nonna Maria"),"settings survive reboot (NVS)");
  ultron_config_apply_form("region=US");
  CHECK(!strcmp(ultron_config_get("region",""),"US") && !strcmp(ultron_config_get("home_lang",""),"it"),"changing one field keeps the others");
  char big[400]; memset(big,'a',399); big[399]=0;
  CHECK(ultron_config_set("ha_token",big)==ESP_ERR_INVALID_SIZE,"oversized value refused, no overflow");
  CHECK(ultron_config_set("not_a_key","x")==ESP_ERR_INVALID_ARG,"unknown key refused");
  // Voices from the setup page
  n=ultron_config_apply_form("voice_engine=realtime&voice_bob=ballad&voice_maya=onyx&voice_faye=%3Cscript%3E&voice_engine=x");
  CHECK(n==2,"voice settings: valid engine + realtime voice saved, retired/unknown voices refused");
  CHECK(!strcmp(ultron_config_get("voice_bob",""),"ballad"),"Bob's voice saved");
  CHECK(!strcmp(ultron_config_get("voice_maya",""),""),"retired Speech-API voice (onyx) refused for Maya");
  CHECK(!strcmp(ultron_config_get("voice_engine",""),"realtime"),"invalid engine value ignored");
  ultron_config_apply_form("voice_bob=default");
  CHECK(!strcmp(ultron_config_get("voice_bob",""),""),"'character default' clears Bob's override");
  ultron_config_apply_form("stt_model=gpt-transcribe");
  CHECK(!strcmp(ultron_config_get("stt_model",""),"gpt-transcribe"),"speech-recognition model saved");
  ultron_config_apply_form("stt_model=bad%22model%3Cx%3E");
  CHECK(!strcmp(ultron_config_get("stt_model",""),"gpt-transcribe"),"malformed model id refused");
  CHECK(ultron_config_apply_form("skin_bob=wireframe&skin_maya=banana")==1 && !strcmp(ultron_config_get("skin_bob",""),"wireframe") && !strcmp(ultron_config_get("skin_maya",""),""),"avatar skin saved, unknown skin refused");
  CHECK(ultron_config_apply_form("ultron_style=current&fx_ultron=on&fx_ultron=loud&ultron_style=evil")==2 && !strcmp(ultron_config_get("ultron_style",""),"current") && !strcmp(ultron_config_get("fx_ultron",""),"on"),"Ultron delivery + chamber effect saved, bad values refused");
  CHECK(ultron_config_apply_form("el_key=sk_0123456789abcdefghijkl&el_voice_ultron=Ab12Cd34Ef56Gh78&ultron_engine=designed")==3,"ElevenLabs key, custom voice ID and engine saved");
  CHECK(ultron_config_apply_form("el_voice_ultron=..%2F..%2Fadmin&ultron_engine=fish&el_key=short")==0 && !strcmp(ultron_config_get("el_voice_ultron",""),"Ab12Cd34Ef56Gh78"),"bad voice ID / engine / key refused, previous kept");
  { char mk[24]; ultron_config_masked("el_key",mk,sizeof mk); CHECK(!strstr(mk,"0123456789abcdef"),"ElevenLabs key never shown in logs"); }
  T_SUMMARY("config");
}
