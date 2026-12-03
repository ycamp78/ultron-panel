#include "fakes.h"
#include "../../../components/ultron_persona/ultron_persona.c"
static char last_spoken[256], last_lang[16]; static int lang_changes; static char last_skin[32], last_name[32];
static void sp(const char*t,const char*l,void*c){(void)c; strncpy(last_spoken,t,255); strncpy(last_lang,l?l:"",15);}
static void st(const ultron_persona_style_t*s,void*c){(void)c; strncpy(last_skin,s->skin_key,31); strncpy(last_name,s->display_name,31);}
static void lc(ultron_lang_id_t l,const ultron_lang_desc_t*d,void*c){(void)l;(void)d;(void)c; lang_changes++;}
int main(void){
  printf("== Persona + language unit tests ==\n");
  ultron_persona_config_t cfg={ .default_lang=ULTRON_LANG_EN, .hooks={.speak=sp,.apply_style=st,.on_language_change=lc} };
  CHECK(ultron_persona_init(&cfg)==ESP_OK,"init succeeds");
  CHECK(ultron_persona_active()==ULTRON_PERSONA_ULTRON,"default persona is Ultron");
  CHECK(ultron_persona_active_lang()==ULTRON_LANG_EN,"default language is English");
  const char *names[]={"Ultron","Buddy","Bob","Faye","Maya","Cassie"};
  for(int p=0;p<ULTRON_PERSONA_MAX;p++){ char m[96];
    ultron_persona_switch((ultron_persona_id_t)p);
    snprintf(m,96,"switch -> %s applies display name",names[p]); CHECK(!strcmp(last_name,names[p]),m);
    snprintf(m,96,"switch -> %s speaks a greeting",names[p]); CHECK(last_spoken[0]!=0,m);
    snprintf(m,96,"%s system prompt names the persona",names[p]);
    char up[16]; int i=0; for(;names[p][i];i++) up[i]=names[p][i]&~0x20; up[i]=0;
    CHECK(strstr(ultron_persona_system_prompt(),up)!=NULL,m);
  }
  CHECK(strstr(ultron_persona_system_prompt(),"JEROME")==NULL && strstr(ultron_persona_system_prompt(),"VERA")==NULL,"no leftover JEROME/VERA names");
  CHECK(ultron_persona_switch(ULTRON_PERSONA_MAX)==ESP_ERR_INVALID_ARG,"invalid persona rejected");
  const char *stt[]={"en","it","fr","es","de","el","ar","zh","ja","pt","ru","ko"};
  for(int l=0;l<ULTRON_LANG_MAX;l++){ char m[96];
    ultron_persona_set_language((ultron_lang_id_t)l);
    snprintf(m,96,"lang %-10s STT tag=%s",ultron_persona_lang_desc(l)->name,stt[l]); CHECK(!strcmp(ultron_persona_stt_tag(),stt[l]),m);
    for(int p=0;p<ULTRON_PERSONA_MAX;p++){ if(!GREETINGS[p][l]||!GREETINGS[p][l][0]){ snprintf(m,96,"greeting missing p=%d l=%d",p,l); CHECK(0,m);} }
  }
  CHECK(lang_changes==ULTRON_LANG_MAX,"on_language_change fired for every language");
  CHECK(ultron_persona_lang_desc(ULTRON_LANG_AR)->rtl && !ultron_persona_lang_desc(ULTRON_LANG_IT)->rtl,"Arabic is RTL, Italian is not");
  ultron_persona_set_language(ULTRON_LANG_IT); ultron_persona_switch(ULTRON_PERSONA_BOB);
  CHECK(!strcmp(last_lang,"it-IT"),"Bob in Italian -> TTS tag it-IT");
  CHECK(!strcmp(last_spoken,"Buongiorno. Come posso esserle utile?"),"Bob greets formally in Italian");
  CHECK(strstr(ultron_persona_system_prompt(),"Rispondi in italiano")!=NULL,"prompt instructs reply in Italian");
  // NVS persistence across reboot
  ultron_persona_set_language(ULTRON_LANG_JA);
  ultron_persona_init(&cfg);
  CHECK(ultron_persona_active_lang()==ULTRON_LANG_JA,"language survives reboot (NVS)");
  // member preferred language + role gating
  ultron_persona_set_language(ULTRON_LANG_EN);
  ultron_member_t g={.person_id="giulia",.name="Giulia",.role=ULTRON_ROLE_PARTNER,.preferred_lang=ULTRON_LANG_IT};
  ultron_member_t k={.person_id="luca",.name="Luca",.role=ULTRON_ROLE_CHILD,.preferred_lang=ULTRON_LANG_MAX};
  ultron_persona_add_member(&g); ultron_persona_add_member(&k);
  ultron_persona_set_speaker("giulia");
  CHECK(ultron_persona_active_lang()==ULTRON_LANG_IT,"Giulia recognised -> switches to her Italian");
  CHECK(ultron_persona_active_role()==ULTRON_ROLE_PARTNER,"Giulia has partner role");
  ultron_persona_set_speaker("luca");
  CHECK(ultron_persona_active_role()==ULTRON_ROLE_CHILD && strstr(ultron_persona_system_prompt(),"no security controls"),"child gets child-safe prompt");
  ultron_persona_set_speaker("stranger");
  CHECK(ultron_persona_active_role()==ULTRON_ROLE_GUEST,"unknown face -> guest");
  CHECK(strlen(ultron_persona_system_prompt())<sizeof(P.prompt_buf)-1,"prompt fits buffer (no truncation)");
  // ── automatic language: understand any language, reply in it ──
  printf("-- automatic language --\n");
  ultron_persona_set_speaker("marco");
  ultron_persona_set_auto_language(true);
  CHECK(ultron_persona_auto_language(),"auto mode ON");
  CHECK(strstr(ultron_persona_system_prompt(),"same language the user just spoke")!=NULL,"prompt: reply in the language spoken");
  CHECK(ultron_persona_on_detected_language("italian") && ultron_persona_active_lang()==ULTRON_LANG_IT,"hears Italian -> replies Italian");
  ultron_persona_switch(ULTRON_PERSONA_FAYE);
  CHECK(!strcmp(last_lang,"it-IT"),"Faye then speaks with Italian TTS");
  CHECK(ultron_persona_on_detected_language("Greek") && ultron_persona_active_lang()==ULTRON_LANG_EL,"next person speaks Greek -> Greek (no switch command)");
  CHECK(ultron_persona_on_detected_language("ja") && !strcmp(ultron_persona_tts_tag(),"ja-JP"),"ISO code 'ja' also accepted");
  { const char *iso[12]={"en","it","fr","es","de","el","ar","zh","ja","pt","ru","ko"}; int okk=1;
    for(int i=0;i<12;i++){ if(!ultron_persona_on_detected_language(iso[i])||ultron_persona_active_lang()!=(ultron_lang_id_t)i) okk=0; }
    CHECK(okk,"all 12 ISO codes from gpt-transcribe switch the reply language"); }
  const char *wn[]={"english","italian","french","spanish","german","greek","arabic","chinese","japanese","portuguese","russian","korean"};
  int ok=1; for(int i=0;i<12;i++){ if(!ultron_persona_on_detected_language(wn[i])||ultron_persona_active_lang()!=(ultron_lang_id_t)i) ok=0; }
  CHECK(ok,"all 12 Whisper language names map correctly");
  ultron_persona_on_detected_language("korean");
  CHECK(!ultron_persona_on_detected_language("dutch") && ultron_persona_active_lang()==ULTRON_LANG_KO,"unsupported 'dutch' keeps TTS lang, prompt still mirrors user");
  int before=lang_changes; ultron_persona_on_detected_language("korean");
  CHECK(lang_changes==before,"same language again -> no redundant change event");
  ultron_persona_init(&cfg);
  CHECK(ultron_persona_auto_language(),"auto mode survives reboot");
  ultron_persona_set_language(ULTRON_LANG_FR);
  CHECK(!ultron_persona_auto_language(),"'always speak French' locks language");
  CHECK(!ultron_persona_on_detected_language("german") && ultron_persona_active_lang()==ULTRON_LANG_FR,"locked: German speech does not change reply language");
  ultron_persona_set_auto_language(true);
  ultron_persona_add_member(&(ultron_member_t){.person_id="nonna",.name="Nonna",.role=ULTRON_ROLE_ELDER,.preferred_lang=ULTRON_LANG_IT});
  ultron_persona_set_speaker("nonna"); ultron_persona_switch(ULTRON_PERSONA_CASSIE);
  CHECK(ultron_persona_auto_language(),"recognising a member does not turn auto off");
  CHECK(strlen(ultron_persona_system_prompt())<sizeof(P.prompt_buf)-1,"longest prompt (Cassie+elder+auto) fits buffer");
  // owner fallback when no cameras can recognise anyone
  ultron_persona_set_default_role(ULTRON_ROLE_PRIMARY);
  ultron_persona_set_speaker("");
  CHECK(ultron_persona_active_role()==ULTRON_ROLE_PRIMARY,"no cameras: person at the panel is the owner");
  ultron_persona_set_default_role(ULTRON_ROLE_GUEST);
  ultron_persona_set_speaker("someone_unknown");
  CHECK(ultron_persona_active_role()==ULTRON_ROLE_GUEST,"with cameras: unknown face stays a guest");
    // Language from the words, when speech recognition isn't sure
  { struct { const char *t, *want; } G[] = {
      {"Accendi le luci in cucina per favore","it"}, {"Allume les lumières du salon, s'il te plaît","fr"},
      {"Enciende las luces de la cocina","es"}, {"Mach bitte das Licht in der Küche an","de"},
      {"Acende as luzes da sala, obrigado","pt"}, {"Turn on the lights in the kitchen please","en"},
      {"Γεια σου, άναψε τα φώτα","el"}, {"شغّل الأضواء من فضلك","ar"}, {"打开客厅的灯","zh"},
      {"リビングの電気をつけて","ja"}, {"거실 불 켜줘","ko"}, {"Включи свет на кухне","ru"},
      {"예약 확인해 줘","ko"}, {"ÉTEINS LA MUSIQUE","fr"}, {"Ciao, è pronto il caffè?","it"},
      {"¿Dónde está mi teléfono?","es"}, {"Não sei, você pode ajudar?","pt"} };
    int ok=1; for (size_t i=0;i<sizeof G/sizeof G[0];i++){ const char *g=ultron_persona_guess_language(G[i].t);
      if(!g||strcmp(g,G[i].want)){ ok=0; printf("   guess(%s)=%s want %s\n",G[i].t,g?g:"NULL",G[i].want);} }
    CHECK(ok,"language read from the words in all 12 languages (+ capitals, accents, punctuation)");
    CHECK(ultron_persona_guess_language("ok")==NULL && ultron_persona_guess_language("a")==NULL && ultron_persona_guess_language("")==NULL,"one ambiguous word -> not sure (keeps current language)");
    CHECK(ultron_persona_guess_language("Marco")==NULL && ultron_persona_guess_language("12:30")==NULL,"names and numbers alone -> not sure");
    CHECK(ultron_persona_guess_language("Book a room for an hour")!=NULL && !strcmp(ultron_persona_guess_language("Book a room for an hour"),"en"),"'a'/'an' don't trigger other languages");
    char big[600]; memset(big,'x',599); big[599]=0; CHECK(ultron_persona_guess_language(big)==NULL,"very long unknown word handled safely");
    CHECK(ultron_persona_guess_language("\xC3")==NULL,"broken UTF-8 handled safely");
  }
  T_SUMMARY("persona");
}
