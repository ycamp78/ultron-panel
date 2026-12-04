#include "fakes.h"
#include "../../../components/altheon_config/altheon_config.c"
int main(void){
  printf("== Settings (NVS) + setup page tests ==\n");
  altheon_config_init();
  CHECK(!altheon_config_ready(),"fresh panel: not ready (no AI key)");
  CHECK(!strcmp(altheon_config_get("region","EU"),"EU"),"missing value -> fallback");
  char m[32]; altheon_config_masked("openai_key",m,sizeof m); CHECK(!strcmp(m,"not set"),"masked shows 'not set'");
  const char *form="ssid=Casa+Rossi&pass=p%40ss%26w0rd&openai_key=sk-proj-ABCDEFGHIJKLMNOPQRSTUVWX1234&ai_base="
                   "&relay_url=https%3A%2F%2Frelay.example.com&device_token=t0k&home_name=Nonna+Maria"
                   "&address=Via+Roma+1%2C+Milano&region=IT&home_lang=it&setup_pass=short&unknown=x";
  int n=altheon_config_apply_form(form);
  CHECK(n==7,"setup page saves the 7 filled settings (ssid/pass left to Wi-Fi, empty/unknown/short skipped)");
  CHECK(altheon_config_ready(),"AI key present -> ready");
  CHECK(!strcmp(altheon_config_get("relay_url",""),"https://relay.example.com"),"URL-encoded relay URL decoded");
  CHECK(!strcmp(altheon_config_get("address",""),"Via Roma 1, Milano"),"address with comma and spaces decoded");
  CHECK(!strcmp(altheon_config_get("setup_pass","altheon1234"),"altheon1234"),"setup password under 8 chars refused");
  CHECK(!strcmp(altheon_config_get("ai_base","https://api.openai.com/v1"),"https://api.openai.com/v1"),"empty field keeps default");
  altheon_config_masked("openai_key",m,sizeof m); CHECK(strstr(m,"sk-")&&strstr(m,"1234")&&!strstr(m,"ABCDEF"),"key is masked in logs");
  altheon_config_init();
  CHECK(!strcmp(altheon_config_get("home_name",""),"Nonna Maria"),"settings survive reboot (NVS)");
  altheon_config_apply_form("region=US");
  CHECK(!strcmp(altheon_config_get("region",""),"US") && !strcmp(altheon_config_get("home_lang",""),"it"),"changing one field keeps the others");
  char big[400]; memset(big,'a',399); big[399]=0;
  CHECK(altheon_config_set("ha_token",big)==ESP_ERR_INVALID_SIZE,"oversized value refused, no overflow");
  CHECK(altheon_config_set("not_a_key","x")==ESP_ERR_INVALID_ARG,"unknown key refused");
  // Voices from the setup page
  n=altheon_config_apply_form("voice_engine=realtime&voice_bob=ballad&voice_maya=onyx&voice_faye=%3Cscript%3E&voice_engine=x");
  CHECK(n==2,"voice settings: valid engine + realtime voice saved, retired/unknown voices refused");
  CHECK(!strcmp(altheon_config_get("voice_bob",""),"ballad"),"Bob's voice saved");
  CHECK(!strcmp(altheon_config_get("voice_maya",""),""),"retired Speech-API voice (onyx) refused for Maya");
  CHECK(!strcmp(altheon_config_get("voice_engine",""),"realtime"),"invalid engine value ignored");
  altheon_config_apply_form("voice_bob=default");
  CHECK(!strcmp(altheon_config_get("voice_bob",""),""),"'character default' clears Bob's override");
  altheon_config_apply_form("stt_model=gpt-transcribe");
  CHECK(!strcmp(altheon_config_get("stt_model",""),"gpt-transcribe"),"speech-recognition model saved");
  altheon_config_apply_form("stt_model=bad%22model%3Cx%3E");
  CHECK(!strcmp(altheon_config_get("stt_model",""),"gpt-transcribe"),"malformed model id refused");
  CHECK(altheon_config_apply_form("skin_bob=wireframe&skin_maya=banana")==1 && !strcmp(altheon_config_get("skin_bob",""),"wireframe") && !strcmp(altheon_config_get("skin_maya",""),""),"avatar skin saved, unknown skin refused");
  CHECK(altheon_config_apply_form("altheon_style=current&fx_altheon=on&fx_altheon=loud&altheon_style=evil")==2 && !strcmp(altheon_config_get("altheon_style",""),"current") && !strcmp(altheon_config_get("fx_altheon",""),"on"),"Altheon delivery + chamber effect saved, bad values refused");
  CHECK(altheon_config_apply_form("el_key=sk_0123456789abcdefghijkl&el_voice=Ab12Cd34Ef56Gh78&altheon_engine=designed")==3,"ElevenLabs key, custom voice ID and engine saved");
  CHECK(altheon_config_apply_form("el_voice=..%2F..%2Fadmin&altheon_engine=fish&el_key=short")==0 && !strcmp(altheon_config_get("el_voice",""),"Ab12Cd34Ef56Gh78"),"bad voice ID / engine / key refused, previous kept");
  CHECK(altheon_config_apply_form("el_buddy=auto&el_bob=openai&el_cassie=Dzlw1nIlAqiOOW6J7qo1&el_voice=auto")==4 && !strcmp(altheon_config_get("el_cassie",""),"Dzlw1nIlAqiOOW6J7qo1"),"per-character ElevenLabs voice: native, OpenAI or a fixed voice");
  CHECK(altheon_config_apply_form("el_faye=..%2Fx&el_maya=hello&el_voice=openai")==0 && !strcmp(altheon_config_get("el_voice",""),"auto"),"bad character voices refused");
  CHECK(altheon_config_apply_form("vision_url=http%3A%2F%2F192.168.1.10%3A8099%2F&backdrop=off&backdrop_cam=cam_living")==3 && !strcmp(altheon_config_get("vision_url",""),"http://192.168.1.10:8099"),"camera service address, backdrop on/off and camera saved");
  CHECK(altheon_config_apply_form("vision_url=ftp%3A%2F%2Fx&backdrop=maybe&backdrop_cam=..%2Fx")==0 && altheon_config_apply_form("vision_url=http%3A%2F%2Fh%2Fevil%2Fpath")==0,"bad camera settings refused");
  CHECK(altheon_config_apply_form("door_mode=guard&owner_phone=%2B39+333-123+4567&security_phone=%2B39+02+1234567")==3 && !strcmp(altheon_config_get("owner_phone",""),"+393331234567"),"front door mode, owner and security numbers saved");
  CHECK(altheon_config_apply_form("voice_out=everywhere")==1 && altheon_config_apply_form("voice_out=moon")==0 && !strcmp(altheon_config_get("voice_out",""),"everywhere"),"voice output setting");
  CHECK(altheon_config_apply_form("door_mode=shoot&owner_phone=112&security_phone=911&owner_phone=abc123456")==0 && !strcmp(altheon_config_get("door_mode",""),"guard"),"emergency numbers / bad values refused as contacts");
  { char mk[24]; altheon_config_masked("el_key",mk,sizeof mk); CHECK(!strstr(mk,"0123456789abcdef"),"ElevenLabs key never shown in logs"); }
  T_SUMMARY("config");
}
