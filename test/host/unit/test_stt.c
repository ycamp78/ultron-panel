// Speech-to-text migration: gpt-transcribe (new) + whisper-1 (retires 2027-02-26).
#include "fakes.h"
#include "../../../components/altheon_audio/altheon_stt.c"
int main(void){
  printf("== Speech recognition (gpt-transcribe, whisper-1 fallback) ==\n");
  char h[700]; const char *B="----b";
  int n=altheon_stt_form_head(h,sizeof h,B,"gpt-transcribe",NULL);
  CHECK(n>0 && strstr(h,"name=\"model\"\r\n\r\ngpt-transcribe\r\n") && strstr(h,"filename=\"a.wav\""),"gpt-transcribe: model + WAV file part");
  CHECK(!strstr(h,"response_format") && !strstr(h,"language"),"gpt-transcribe auto mode: no format, no language hint (it detects)");
  altheon_stt_form_head(h,sizeof h,B,"gpt-transcribe","it");
  CHECK(strstr(h,"name=\"languages[]\"\r\n\r\nit\r\n") && !strstr(h,"name=\"language\""),"hint sent as languages[] only (never both fields)");
  altheon_stt_form_head(h,sizeof h,B,NULL,NULL);
  CHECK(strstr(h,"\r\n\r\ngpt-transcribe\r\n")!=NULL,"default model is gpt-transcribe");
  altheon_stt_form_head(h,sizeof h,B,"whisper-1","it");
  CHECK(strstr(h,"verbose_json") && strstr(h,"name=\"language\"\r\n\r\nit\r\n") && !strstr(h,"languages[]"),"whisper-1 fallback keeps the old request shape");
  CHECK(altheon_stt_is_legacy("whisper-1") && !altheon_stt_is_legacy("gpt-transcribe"),"legacy model detection");
  CHECK(altheon_stt_form_head(h,40,B,"gpt-transcribe",NULL)<0,"tiny buffer refused, no overflow");
  char t[64],l[16];
  const char *r1="{\"text\":\"Bonjour, pouvez-vous m'entendre ?\",\"languages\":[{\"code\":\"fr\"}]}";
  CHECK(!altheon_stt_parse(r1,strlen(r1),t,sizeof t,l,sizeof l) && !strcmp(l,"fr") && strstr(t,"Bonjour"),"gpt-transcribe reply: text + language code");
  const char *r2="{\"text\":\"你好\",\"languages\":[{\"code\":\"zh-CN\"}]}";
  CHECK(!altheon_stt_parse(r2,strlen(r2),t,sizeof t,l,sizeof l) && !strcmp(l,"zh") && !strcmp(t,"你好"),"region code trimmed (zh-CN -> zh), UTF-8 kept");
  const char *r3="{\"text\":\"Ciao\",\"languages\":[]}";
  CHECK(!altheon_stt_parse(r3,strlen(r3),t,sizeof t,l,sizeof l) && l[0]==0,"unsure language -> empty (keeps current reply language)");
  const char *r4="{\"text\":\"Ciao\",\"language\":\"Italian\",\"segments\":[]}";
  CHECK(!altheon_stt_parse(r4,strlen(r4),t,sizeof t,l,sizeof l) && !strcmp(l,"italian"),"whisper-1 verbose_json reply still understood");
  const char *r5="{\"error\":{\"message\":\"The model `gpt-transcribe` does not exist\"}}";
  CHECK(altheon_stt_parse(r5,strlen(r5),t,sizeof t,l,sizeof l)!=0,"error reply -> failure (triggers whisper-1 fallback)");
  CHECK(altheon_stt_parse("{bad",4,t,sizeof t,l,sizeof l)!=0,"garbage reply -> failure");
  char small[6]; const char *r6="{\"text\":\"a very long transcript\"}";
  CHECK(!altheon_stt_parse(r6,strlen(r6),small,sizeof small,l,sizeof l) && strlen(small)==5,"long transcript truncated safely");
  T_SUMMARY("stt");
}
