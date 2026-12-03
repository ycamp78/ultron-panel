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
  T_SUMMARY("home");
}
