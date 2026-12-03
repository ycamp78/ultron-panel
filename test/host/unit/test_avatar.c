// Living avatars: skin names, frame pack, frame choice, blinking.
#include "fakes.h"
#include "../../../components/ultron_avatar/ultron_avatar_core.c"
int main(void){
  printf("== Living avatars ==\n");
  CHECK(!strcmp(ultron_avatar_default_skin("ultron"),"sentinel") && !strcmp(ultron_avatar_default_skin("bob"),"portrait") && !strcmp(ultron_avatar_default_skin("cassie"),"oracle"),"each character has its own face");
  CHECK(!strcmp(ultron_avatar_default_skin("nobody"),"orb") && !strcmp(ultron_avatar_default_skin(NULL),"orb"),"unknown character -> orb");
  CHECK(!strcmp(ultron_avatar_skin_lookup("Holo grid"),"holo") && !strcmp(ultron_avatar_skin_lookup("the WIREFRAME one"),"wireframe") && !strcmp(ultron_avatar_skin_lookup("oracle"),"oracle"),"skin names matched from speech");
  CHECK(!strcmp(ultron_avatar_skin_lookup("Bob's face"),"portrait") && !strcmp(ultron_avatar_skin_lookup("like Cassie"),"oracle"),"'Bob's face' / 'like Cassie' -> that character's skin");
  CHECK(ultron_avatar_skin_lookup("banana")==NULL && ultron_avatar_skin_lookup("")==NULL && ultron_avatar_skin_lookup(NULL)==NULL,"unknown skin refused");
  // real pack built from the artwork
  FILE *f=fopen("../../../components/ultron_avatar/assets/avatars.bin","rb"); static uint8_t pk[2000000]; size_t L=f?fread(pk,1,sizeof pk,f):0; if(f)fclose(f);
  CHECK(L>100000 && !memcmp(pk,"UAV1",4),"avatars.bin present and valid");
  const char *who[6]={"ultron","buddy","bob","faye","maya","cassie"}; int all=1;
  for(int s=0;ULTRON_SKINS[s].key;s++) for(int w=0;w<6;w++) for(int fr=0;fr<5;fr++){ const uint8_t *j; size_t n;
    if(ultron_avatar_pack_find(pk,L,ULTRON_SKINS[s].key,who[w],fr,&j,&n) || j[0]!=0xFF || j[1]!=0xD8 || j[n-2]!=0xFF || j[n-1]!=0xD9) all=0; }
  CHECK(all,"all 9 skins x 6 characters x 5 frames found, each a complete JPEG");
  { const uint8_t *a,*b; size_t na,nb; ultron_avatar_pack_find(pk,L,"orb","maya",0,&a,&na); ultron_avatar_pack_find(pk,L,"orb","faye",0,&b,&nb);
    CHECK(a!=b,"tinted skins are drawn in each character's colour"); }
  { const uint8_t *a,*b; size_t na,nb; ultron_avatar_pack_find(pk,L,"portrait","bob",0,&a,&na); ultron_avatar_pack_find(pk,L,"portrait","maya",0,&b,&nb);
    CHECK(a==b,"own skins look the same on whoever wears them"); }
  // baseline JPEG only (the panel's decoder can't do progressive): no SOF2 marker
  { const uint8_t *j; size_t n; ultron_avatar_pack_find(pk,L,"sentinel","ultron",0,&j,&n); int prog=0; for(size_t i=0;i+1<n;i++) if(j[i]==0xFF&&j[i+1]==0xC2) prog=1;
    CHECK(!prog,"frames are baseline JPEG (decodable on the panel)"); }
  const uint8_t *j; size_t n;
  CHECK(ultron_avatar_pack_find(pk,L,"sentinel","ultron",5,&j,&n)<0 && ultron_avatar_pack_find(pk,L,"nope","ultron",0,&j,&n)<0,"missing frame/skin -> not found");
  uint8_t bad[64]; memcpy(bad,pk,64); CHECK(ultron_avatar_pack_find(bad,64,"sentinel","ultron",0,&j,&n)<0,"truncated pack refused (no out-of-bounds read)");
  CHECK(ultron_avatar_pack_find((const uint8_t*)"JUNKJUNK",8,"orb","bob",0,&j,&n)<0,"wrong magic refused");
  CHECK(ultron_avatar_pick_frame(0,false)==0 && ultron_avatar_pick_frame(0,true)==1,"idle: eyes open / blink");
  CHECK(ultron_avatar_pick_frame(.2f,false)==2 && ultron_avatar_pick_frame(.5f,false)==3 && ultron_avatar_pick_frame(.9f,false)==4,"mouth opens with speaker loudness");
  CHECK(ultron_avatar_pick_frame(.5f,true)==3,"while talking the mouth wins over a blink");
  uint32_t nx=0,en=0; int blinks=0,on=0;
  for(uint32_t t=1;t<60000;t+=30){ bool b=ultron_avatar_blink(t,&nx,&en,(uint32_t)(t*2654435761u)); if(b&&!on) blinks++; on=b; }
  CHECK(blinks>=8 && blinks<=25,"blinks naturally every few seconds");
  T_SUMMARY("avatar");
}
