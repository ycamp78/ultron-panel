// Home page devices: Home Assistant states -> heaters + wireless devices.
#include "fakes.h"
#include "../../../components/altheon_home/altheon_home.c"
int main(void){
  printf("== Home page: heaters + wireless devices ==\n");
  const char *S="["
   "{\"entity_id\":\"device_tracker.marco_iphone\",\"state\":\"home\",\"attributes\":{\"friendly_name\":\"Marco iPhone\",\"source_type\":\"router\"}},"
   "{\"entity_id\":\"device_tracker.airpods\",\"state\":\"home\",\"attributes\":{\"friendly_name\":\"AirPods\",\"source_type\":\"bluetooth_le\"}},"
   "{\"entity_id\":\"device_tracker.old_tablet\",\"state\":\"not_home\",\"attributes\":{\"friendly_name\":\"Old tablet\",\"source_type\":\"router\"}},"
   "{\"entity_id\":\"light.salotto\",\"state\":\"on\",\"attributes\":{\"friendly_name\":\"Salotto\"}},"
   "{\"entity_id\":\"switch.stufa_bagno\",\"state\":\"off\",\"attributes\":{\"friendly_name\":\"Stufa bagno\"}},"
   "{\"entity_id\":\"switch.tv_plug\",\"state\":\"on\",\"attributes\":{\"friendly_name\":\"TV plug\"}},"
   "{\"entity_id\":\"climate.living_room\",\"state\":\"heat\",\"attributes\":{\"friendly_name\":\"Living room\",\"current_temperature\":19.5,\"temperature\":21}},"
   "{\"entity_id\":\"media_player.kitchen\",\"state\":\"off\",\"attributes\":{\"friendly_name\":\"Kitchen speaker\"}},"
   "{\"entity_id\":\"sensor.power\",\"state\":\"120\",\"attributes\":{}},"
   "{\"entity_id\":\"climate.broken\",\"state\":\"unavailable\",\"attributes\":{}}]";
  altheon_home_item_t it[24]; int n=altheon_home_parse(S,it,24);
  CHECK(n==6,"6 items: offline/unavailable devices, sensors and an off speaker left out");
  CHECK(it[0].kind==AH_HEATER && it[1].kind==AH_HEATER && !strcmp(it[1].name,"Stufa bagno"),"heaters first, incl. a plug named 'Stufa' (Italian heater)");
  const altheon_home_item_t *c=altheon_home_find(it,n,"living",AH_HEATER);
  CHECK(c && c->on && fabsf(c->temp-19.5f)<.01 && fabsf(c->target-21)<.01,"thermostat: heating, 19.5 now, set to 21");
  int wifi=0,bt=0; for(int i=0;i<n;i++){ if(it[i].kind==AH_WIFI) wifi++; if(it[i].kind==AH_BT) bt++; }
  CHECK(wifi==1 && bt==1 && it[n-1].kind>=AH_WIFI,"connected Wi-Fi and Bluetooth devices shown, last");
  CHECK(altheon_home_find(it,n,"bagno",AH_HEATER)==&it[1] && altheon_home_find(it,n,NULL,AH_HEATER)==&it[0] && !altheon_home_find(it,n,"garage",AH_HEATER),"find heater by room words; default = first; unknown room = none");
  char p[96]; char *b=NULL;
  CHECK(!altheon_home_service(c,"set",21.3f,p,sizeof p,&b) && !strcmp(p,"/api/services/climate/set_temperature") && strstr(b,"\"temperature\":21.5") && strstr(b,"\"hvac_mode\":\"heat\""),"set temperature (rounded to 0.5, heat mode)"); free(b);
  CHECK(altheon_home_service(c,"set",45,p,sizeof p,&b)<0 && altheon_home_service(c,"set",2,p,sizeof p,&b)<0,"unsafe temperatures refused");
  CHECK(!altheon_home_service(c,"toggle",NAN,p,sizeof p,&b) && !strcmp(p,"/api/services/climate/turn_off"),"tap on a heating thermostat turns it off"); free(b);
  CHECK(!altheon_home_service(&it[1],"on",NAN,p,sizeof p,&b) && !strcmp(p,"/api/services/switch/turn_on") && altheon_home_service(&it[1],"set",21,p,sizeof p,&b)<0,"heater plug: on/off only"); free(b);
  const altheon_home_item_t *ph=NULL; for(int i=0;i<n;i++) if(it[i].kind==AH_WIFI) ph=&it[i];
  CHECK(ph && altheon_home_service(ph,"toggle",NAN,p,sizeof p,&b)<0,"phones and other trackers can't be switched");
  altheon_home_item_t evil={.entity="climate.x\"/../../",.kind=AH_HEATER,.controllable=true,.target=20};
  CHECK(altheon_home_service(&evil,"on",NAN,p,sizeof p,&b)<0,"odd entity ids refused");
  char d[112]; altheon_home_describe(c,d,sizeof d); CHECK(strstr(d,"heating") && strstr(d,"21.0"),"described for the agent");
  CHECK(altheon_home_parse("nope",it,24)==0 && altheon_home_parse(NULL,it,24)==0,"broken answer -> nothing");
      { char pb[400];
      CHECK(!altheon_home_play_body("media_player.kitchen", "http://hub:8099/clip/ab.wav", pb, sizeof pb) &&
            strstr(pb, "\"entity_id\":\"media_player.kitchen\"") && strstr(pb, "\"announce\":true"), "smart speaker play body");
      CHECK(altheon_home_play_body("light.kitchen", "http://x", pb, sizeof pb) == -1, "only media players");
      CHECK(altheon_home_play_body("media_player.k", "http://x\",\"y", pb, sizeof pb) == -1, "url checked");
      CHECK(altheon_home_play_body("media_player.k", "file:///etc", pb, sizeof pb) == -1, "http only"); }
    { char pa[96], bo[200];
      CHECK(!altheon_home_control_body("light.kitchen","brightness",40,pa,sizeof pa,bo,sizeof bo) && !strcmp(pa,"/api/services/light/turn_on") && strstr(bo,"\"brightness_pct\":40"),"dim a light");
      CHECK(!altheon_home_control_body("cover.living_blinds","close",NAN,pa,sizeof pa,bo,sizeof bo) && !strcmp(pa,"/api/services/cover/close_cover"),"close the blinds");
      CHECK(!altheon_home_control_body("scene.movie_night","activate",NAN,pa,sizeof pa,bo,sizeof bo) && !strcmp(pa,"/api/services/scene/turn_on"),"scene");
      CHECK(!altheon_home_control_body("media_player.tv","volume",30,pa,sizeof pa,bo,sizeof bo) && strstr(bo,"0.30"),"volume");
      CHECK(!altheon_home_control_body("lock.front_door","lock",NAN,pa,sizeof pa,bo,sizeof bo),"lock the door");
      CHECK(altheon_home_control_body("lock.front_door","unlock",NAN,pa,sizeof pa,bo,sizeof bo)==-1,"never unlock by voice");
      CHECK(altheon_home_control_body("light.x\",\"y","on",NAN,pa,sizeof pa,bo,sizeof bo)==-1,"entity id checked");
      CHECK(altheon_home_control_body("light.k","brightness",140,pa,sizeof pa,bo,sizeof bo)==-1,"brightness range"); }
    printf("== Heating follows people ==\n");
  { altheon_heat_cfg_t c={.on=true,.comfort=21,.eco=18,.away=16,.empty_min=15,.hold_min=120}; char m;
    CHECK(altheon_heat_target(&c,0,true,-1,NAN,&m)==21 && m=='c',"people in the room -> comfort 21");
    CHECK(altheon_heat_target(&c,10*60000L,true,-1,NAN,&m)==21 && m=='c',"left 10 min ago -> still comfort (no flicker)");
    CHECK(altheon_heat_target(&c,20*60000L,true,-1,NAN,&m)==18 && m=='e',"room empty 20 min, someone home -> eco 18");
    CHECK(altheon_heat_target(&c,-1,false,-1,NAN,&m)==16 && m=='a',"nobody home -> away 16");
    CHECK(altheon_heat_target(&c,0,true,30*60000L,23,&m)==23 && m=='m',"set by hand 30 min ago -> kept");
    CHECK(altheon_heat_target(&c,0,true,3*3600000L,23,&m)==21 && m=='c',"hand setting expires after 2 h");
    altheon_heat_cfg_t cold=c; cold.away=3; CHECK(altheon_heat_target(&cold,-1,false,-1,NAN,&m)==7,"never below frost protection 7");
    altheon_home_item_t lr={.name="Living room",.entity="climate.living_room"}, sal={.name="Salotto",.entity="climate.salotto"}, k={.name="Kitchen",.entity="climate.k"};
    CHECK(altheon_heat_zone_match(&lr,"living") && altheon_heat_zone_match(&sal,"living") && altheon_heat_zone_match(&lr,"salotto"),"camera zone 'living' = Living room = Salotto");
    CHECK(!altheon_heat_zone_match(&k,"living") && altheon_heat_zone_match(&k,"cucina") && !altheon_heat_zone_match(&k,""),"kitchen only follows kitchen cameras");
    lr.kind=AH_HEATER; lr.target=21; lr.temp=19.5; lr.on=true; lr.people=2; lr.mode='c'; char d2[160]; altheon_home_describe(&lr,d2,sizeof d2);
    CHECK(strstr(d2,"comfort") && strstr(d2,"2 people"),"agent hears why: 2 people, comfort"); }
  { const char *P="[{\"entity_id\":\"device_tracker.marco_iphone\",\"state\":\"home\",\"attributes\":{\"friendly_name\":\"Marco iPhone\",\"source_type\":\"router\"}},{\"entity_id\":\"device_tracker.tv\",\"state\":\"home\",\"attributes\":{\"friendly_name\":\"Smart TV\",\"source_type\":\"router\"}}]";
    altheon_home_item_t q[4]; int nq=altheon_home_parse(P,q,4); CHECK(nq==2 && q[0].phone && !q[1].phone,"a phone at home counts as someone home; the TV doesn't"); }
  T_SUMMARY("home");
}
