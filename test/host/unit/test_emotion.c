// The feeling behind a reply: tags are read and never spoken.
#include "fakes.h"
#include "../../../components/altheon_avatar/altheon_emotion.c"
int main(void){
  { const char *r; altheon_emotion_t e;
    e=altheon_emotion_take("[laugh] That's a good one!",&r); CHECK(e==ALTHEON_EMO_LAUGH && !strcmp(r,"That's a good one!"),"emotion: [laugh] tag read and not spoken");
    e=altheon_emotion_take("  [Sarcastic]Oh sure, the plants will water themselves.",&r); CHECK(e==ALTHEON_EMO_SMIRK && r[0]=='O',"emotion: sarcastic tag, any case");
    e=altheon_emotion_take("[concerned] The front door is still open.",&r); CHECK(e==ALTHEON_EMO_WORRY,"emotion: concerned");
    e=altheon_emotion_take("[sad] I'm sorry to hear that.",&r); CHECK(e==ALTHEON_EMO_SAD,"emotion: sad");
    e=altheon_emotion_take("Ahahah, bellissima!",&r); CHECK(e==ALTHEON_EMO_LAUGH && r[0]=='A',"emotion: laughter in the words, text kept");
    e=altheon_emotion_take("Oh no \xF0\x9F\x98\xA2",&r); CHECK(e==ALTHEON_EMO_SAD,"emotion: crying emoji");
    e=altheon_emotion_take("The heating is on.",&r); CHECK(e==ALTHEON_EMO_NONE,"emotion: none");
    e=altheon_emotion_take("I said [laugh] later",&r); CHECK(e==ALTHEON_EMO_NONE && r[0]=='I',"emotion: tag only at the start");
    CHECK(altheon_emotion_take(NULL,&r)==ALTHEON_EMO_NONE,"emotion: null");
    e=altheon_emotion_take("[flirty] You look great today.",&r); CHECK(e==ALTHEON_EMO_FLIRT && r[0]=='Y',"emotion: flirty");
    CHECK(!strcmp(altheon_emotion_skin(ALTHEON_EMO_FLIRT),"live_flirt"),"flirty skin");
    CHECK(!strcmp(altheon_emotion_skin(ALTHEON_EMO_SMIRK),"live_smirk") && !altheon_emotion_skin(ALTHEON_EMO_NONE),"emotion skins");
    for (int k=1;k<ALTHEON_EMO_MAX;k++) CHECK(strlen(altheon_emotion_skin(k))<12,"emotion skin name fits the pack entry"); }
  T_SUMMARY("emotion");
}
