// Living avatars: skin names, frame pack, frame choice, blinking.
#include "fakes.h"
#include "../../../components/altheon_avatar/altheon_avatar_core.c"
int main(void){
  printf("== Living avatars ==\n");
  CHECK(!strcmp(altheon_avatar_default_skin("altheon"),"sentinel") && !strcmp(altheon_avatar_default_skin("bob"),"portrait") && !strcmp(altheon_avatar_default_skin("cassie"),"oracle"),"each character has its own face");
  CHECK(!strcmp(altheon_avatar_default_skin("nobody"),"orb") && !strcmp(altheon_avatar_default_skin(NULL),"orb"),"unknown character -> orb");
  CHECK(!strcmp(altheon_avatar_skin_lookup("Holo grid"),"holo") && !strcmp(altheon_avatar_skin_lookup("the WIREFRAME one"),"wireframe") && !strcmp(altheon_avatar_skin_lookup("oracle"),"oracle"),"skin names matched from speech");
  CHECK(!strcmp(altheon_avatar_skin_lookup("Bob's face"),"portrait") && !strcmp(altheon_avatar_skin_lookup("like Cassie"),"oracle"),"'Bob's face' / 'like Cassie' -> that character's skin");
  CHECK(altheon_avatar_skin_lookup("banana")==NULL && altheon_avatar_skin_lookup("")==NULL && altheon_avatar_skin_lookup(NULL)==NULL,"unknown skin refused");
  // real pack built from the artwork
  FILE *f=fopen("../../../components/altheon_avatar/assets/avatars.bin","rb"); static uint8_t pk[0x9F0000]; size_t L=f?fread(pk,1,sizeof pk,f):0; if(f)fclose(f);
  CHECK(L>100000 && !memcmp(pk,"UAV1",4),"avatars.bin present and valid");
  const char *who[6]={"altheon","buddy","bob","faye","maya","cassie"}; int all=1;
  for(int s=0;ALTHEON_SKINS[s].key;s++) if(strcmp(ALTHEON_SKINS[s].key,"live")) for(int w=0;w<6;w++) for(int fr=0;fr<5;fr++){ const uint8_t *j; size_t n;
    if(altheon_avatar_pack_find(pk,L,ALTHEON_SKINS[s].key,who[w],fr,&j,&n) || j[0]!=0xFF || j[1]!=0xD8 || j[n-2]!=0xFF || j[n-1]!=0xD9) all=0; }
  CHECK(all,"all 9 skins x 6 characters x 5 frames found, each a complete JPEG");
  { const uint8_t *a,*b; size_t na,nb; altheon_avatar_pack_find(pk,L,"orb","maya",0,&a,&na); altheon_avatar_pack_find(pk,L,"orb","faye",0,&b,&nb);
    CHECK(a!=b,"tinted skins are drawn in each character's colour"); }
  { const uint8_t *a,*b; size_t na,nb; altheon_avatar_pack_find(pk,L,"portrait","bob",0,&a,&na); altheon_avatar_pack_find(pk,L,"portrait","maya",0,&b,&nb);
    CHECK(a==b,"own skins look the same on whoever wears them"); }
  // baseline JPEG only (the panel's decoder can't do progressive): no SOF2 marker
  { const uint8_t *j; size_t n; altheon_avatar_pack_find(pk,L,"sentinel","altheon",0,&j,&n); int prog=0; for(size_t i=0;i+1<n;i++) if(j[i]==0xFF&&j[i+1]==0xC2) prog=1;
    CHECK(!prog,"frames are baseline JPEG (decodable on the panel)"); }
  const uint8_t *j; size_t n;
  CHECK(altheon_avatar_pack_find(pk,L,"sentinel","altheon",5,&j,&n)<0 && altheon_avatar_pack_find(pk,L,"nope","altheon",0,&j,&n)<0,"missing frame/skin -> not found");
  uint8_t bad[64]; memcpy(bad,pk,64); CHECK(altheon_avatar_pack_find(bad,64,"sentinel","altheon",0,&j,&n)<0,"truncated pack refused (no out-of-bounds read)");
  CHECK(altheon_avatar_pack_find((const uint8_t*)"JUNKJUNK",8,"orb","bob",0,&j,&n)<0,"wrong magic refused");
  CHECK(altheon_avatar_pick_frame(0,false)==0 && altheon_avatar_pick_frame(0,true)==1,"idle: eyes open / blink");
  CHECK(altheon_avatar_pick_frame(.2f,false)==2 && altheon_avatar_pick_frame(.5f,false)==3 && altheon_avatar_pick_frame(.9f,false)==4,"mouth opens with speaker loudness");
  CHECK(altheon_avatar_pick_frame(.5f,true)==3,"while talking the mouth wins over a blink");
  uint32_t nx=0,en=0; int blinks=0,on=0;
  for(uint32_t t=1;t<60000;t+=30){ bool b=altheon_avatar_blink(t,&nx,&en,(uint32_t)(t*2654435761u)); if(b&&!on) blinks++; on=b; }
  CHECK(blinks>=8 && blinks<=25,"blinks naturally every few seconds");
  printf("== Living video ==\n");
  { bool t=false; int f=0;
    altheon_avatar_live_step(false,40,40,&t,&f); altheon_avatar_live_step(false,40,40,&t,&f);
    CHECK(!t && f==2,"listening: idle clip advances");
    altheon_avatar_live_step(true,40,40,&t,&f); CHECK(t && f==0,"starts speaking: talk clip from the top");
    for(int i=0;i<40;i++) altheon_avatar_live_step(true,40,40,&t,&f); CHECK(t && f==0,"talk clip loops");
    altheon_avatar_live_step(false,40,40,&t,&f); CHECK(!t && f==0,"stops: back to the idle clip");
    altheon_avatar_live_step(true,40,0,&t,&f); CHECK(!t,"no talk clip: stays on idle");
    t=true; f=7; altheon_avatar_live_step(false,0,40,&t,&f); CHECK(t && f==0,"no listening clip: holds the first talking frame, mouth still"); }
  { int ni=altheon_avatar_clip_len(pk,L,"live_idle","altheon"), nt=altheon_avatar_clip_len(pk,L,"live_talk","altheon");
    printf("   (pack: altheon idle %d, talk %d frames)\n",ni,nt);
    CHECK(altheon_avatar_clip_len(pk,L,"live_idle","nobody")==0 && altheon_avatar_clip_len(NULL,0,"live_idle","altheon")==0,"no clip = 0 frames, missing pack safe"); }
  printf("== Home backdrop ==\n");
  { static uint8_t a[240*240]; altheon_avatar_ring_alpha(a,240,96,119);
    CHECK(a[120*240+120]==255 && a[0]==0 && a[120*240+0]==0 && a[120*240+120+105]>0 && a[120*240+120+105]<255,"centre solid, corners show the home, edge fades");
    uint16_t fg[3]={0xFFFF,0xFFFF,0xFFFF}, bg[3]={0,0,0}; uint8_t al[3]={255,0,128};
    altheon_avatar_feather565(fg,bg,al,3,0);
    CHECK(fg[0]==0xFFFF && fg[1]==0 && fg[2]!=0 && fg[2]!=0xFFFF,"blend: face / home / halfway");
    uint16_t sw1[1]={0xFFFF}; altheon_avatar_dim565(sw1,1,128,1); CHECK(sw1[0]!=0xFFFF && sw1[0]!=0,"backdrop dimmed (byte-swapped too)"); }
  printf("== Lip sync ==\n");
  { uint8_t op[10]={0,40,120,250,200,60,10,180,90,30}; int f=0;
    f=altheon_avatar_lip_pick(op,10,0,0.9f); CHECK(f==3 || f==4,"loud voice -> an open-mouth frame just ahead");
    int g=altheon_avatar_lip_pick(op,10,3,0.0f); CHECK(op[g]<=60,"silence -> a closed-mouth frame nearby");
    int ok=1,cur=0; for(int k=0;k<40;k++){int nx=altheon_avatar_lip_pick(op,10,cur,(k%3)/2.0f); int d=((nx-cur)%10+10)%10; if(!(d>=1&&d<=5)&&!(d>=8)) ok=0; cur=nx;}
    CHECK(ok,"always a small step (no jumps across the clip)");
    CHECK(altheon_avatar_lip_pick(NULL,0,0,.5f)==0,"no table: safe"); }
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
  CHECK(L>0 && L<=0x9F0000,"pack fits the avatars partition");
  { static const char *W[]={"altheon","buddy","bob","faye","maya","cassie"};
    for (int k=0;k<6;k++) CHECK(altheon_avatar_clip_len(pk,L,"live_turn",W[k])>8,"every character can turn toward another"); }
  { const uint8_t *mo; size_t ml; CHECK(!altheon_avatar_pack_find(pk,L,"live_mouth","bob",0,&mo,&ml) && (int)ml==altheon_avatar_clip_len(pk,L,"live_talk","bob"),"pack: Bob's mouth table matches his talking clip"); }
  T_SUMMARY("avatar");
}
