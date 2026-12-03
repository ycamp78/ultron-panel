// Altheon custom voice (ElevenLabs): request building + settings.
#include "fakes.h"
#include "../../../components/altheon_audio/altheon_el.c"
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
  T_SUMMARY("el");
}
