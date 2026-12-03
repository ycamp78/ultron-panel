// Altheon custom voice (ElevenLabs): request building + settings.
#include "fakes.h"
#include "../../../components/altheon_audio/altheon_el.c"
#include "../../../components/altheon_audio/altheon_voices.c"
int main(void){
  printf("== Custom voice (ElevenLabs) ==\n");
  char u[200];
  CHECK(!altheon_el_url(u,sizeof u,"AbC123xyz0QwErTy") && !strcmp(u,"https://api.elevenlabs.io/v1/text-to-speech/AbC123xyz0QwErTy/stream?output_format=pcm_24000"),"streaming URL, raw PCM 24 kHz (matches the speaker)");
  CHECK(altheon_el_url(u,sizeof u,"short")<0 && altheon_el_url(u,sizeof u,"abc/../../v1/user")<0 && altheon_el_url(u,sizeof u,"AbC123xyz0?x=1")<0,"bad or injected voice IDs refused");
  CHECK(altheon_el_url(u,20,"AbC123xyz0QwErTy")<0,"tiny buffer refused");
  char *b=altheon_el_body("Buonasera. \"Ogni\" porta è chiusa.\n☾");
  cJSON *j=cJSON_Parse(b);
  CHECK(j && !strcmp(cJSON_GetObjectItem(j,"text")->valuestring,"Buonasera. \"Ogni\" porta è chiusa.\n☾"),"text with quotes, accents, newline and symbols kept intact");
  CHECK(!strcmp(cJSON_GetObjectItem(j,"model_id")->valuestring,"eleven_multilingual_v2") && !cJSON_GetObjectItem(j,"language_code"),"one multilingual model, no per-language switch: same voice in every language");
  cJSON *vs=cJSON_GetObjectItem(j,"voice_settings");
  CHECK(vs && fabs(cJSON_GetObjectItem(vs,"stability")->valuedouble-0.4)<1e-9 && fabs(cJSON_GetObjectItem(vs,"style")->valuedouble-0.45)<1e-9 && fabs(cJSON_GetObjectItem(vs,"speed")->valuedouble-0.92)<1e-9,"voice settings tuned to the owner's performance (expressive, deliberate)");
  cJSON_Delete(j); free(b);

  printf("== ElevenLabs voices for every character and language ==\n");
  { char *b2=altheon_el_body_ex("Ciao",0); cJSON *j2=cJSON_Parse(b2); cJSON *v2=cJSON_GetObjectItem(j2,"voice_settings");
    CHECK(fabs(cJSON_GetObjectItem(v2,"stability")->valuedouble-0.5)<1e-9 && fabs(cJSON_GetObjectItem(v2,"speed")->valuedouble-1.0)<1e-9,"other voices: natural settings, not Altheon's");
    cJSON_Delete(j2); free(b2); }
  static const char *L[]={"it","en","fr","es","de","el","ar","zh","ja","pt","ru","ko"};
  size_t nv; const altheon_voice_t *V=altheon_voices_all(&nv);
  int okc=1; for(int l=0;l<12;l++){ int m=0,f=0; for(size_t i=0;i<nv;i++) if(!strcmp(V[i].lang,L[l])) { if(V[i].gender=='m') m++; else f++; } if(m<3||f<3){okc=0;printf("   %s: %d m %d f\n",L[l],m,f);} }
  CHECK(okc,"all 12 languages have at least 3 male and 3 female voices");
  int okid=1,uniq=1; for(size_t i=0;i<nv;i++){ if(!altheon_el_voice_id_valid(V[i].id)) okid=0; for(size_t k=i+1;k<nv;k++) if(!strcmp(V[i].id,V[k].id)) uniq=0; }
  CHECK(okid && uniq,"every voice ID is well formed and listed once");
  CHECK(!strcmp(altheon_voices_pick("it",'m',0),"W71zT1VwIFFx3mMGH2uZ") && !strcmp(altheon_voices_pick("it",'f',0),"Dzlw1nIlAqiOOW6J7qo1"),"default: the first voice of the character's gender");
  int dist=1; for(int l=0;l<12;l++){ const char *a=altheon_voices_pick(L[l],'m',0),*b=altheon_voices_pick(L[l],'m',1),*c=altheon_voices_pick(L[l],'m',2),*x=altheon_voices_pick(L[l],'f',0),*y=altheon_voices_pick(L[l],'f',1),*z=altheon_voices_pick(L[l],'f',2);
    if(!a||!b||!c||!x||!y||!z||!strcmp(a,b)||!strcmp(b,c)||!strcmp(a,c)||!strcmp(x,y)||!strcmp(y,z)||!strcmp(x,z)) dist=0; }
  CHECK(dist,"in every language Buddy/Bob/Altheon and Faye/Maya/Cassie get different voices");
  CHECK(altheon_voices_pick("it",'m',3)==altheon_voices_pick("it",'m',0) && !altheon_voices_pick("xx",'m',0) && !altheon_voices_pick(NULL,'f',0),"slots wrap; unknown language = none");
  CHECK(!strcmp(altheon_voices_find("chiara"),"Dzlw1nIlAqiOOW6J7qo1") && !strcmp(altheon_voices_find("George"),"JBFqnCBsd6RMkjVDRZzb") && !strcmp(altheon_voices_find("altheon"),"JItBv0c3SHGKxlTNEGSy"),"voices found by name, any case");
  CHECK(!strcmp(altheon_voices_find("Zz9Yy8Xx7Ww6Vv5Uu4"),"Zz9Yy8Xx7Ww6Vv5Uu4") && !altheon_voices_find("nobody") && !altheon_voices_find("../x"),"any well-formed ID accepted; unknown names and junk refused");
  T_SUMMARY("el");
}
