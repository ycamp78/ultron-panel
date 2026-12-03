// Flight tracking: what the user says -> lookup, and the reply built from adsb.lol data.
#include "fakes.h"
#include "../../../components/altheon_flight/altheon_flight.c"
int main(void){
  printf("== Flight tracking (adsb.lol open data) ==\n");
  char id[24], u[160];
  CHECK(altheon_flight_parse("AZ 610",id,sizeof id)==ALTHEON_FL_CALLSIGN && !strcmp(id,"ITY610"),"ticket number AZ 610 -> radio callsign ITY610");
  CHECK(altheon_flight_parse("fr1234",id,sizeof id)==ALTHEON_FL_CALLSIGN && !strcmp(id,"RYR1234"),"Ryanair FR1234 -> RYR1234, any case");
  CHECK(altheon_flight_parse("U2 8123",id,sizeof id)==ALTHEON_FL_CALLSIGN && !strcmp(id,"EZY8123"),"easyJet U2 -> EZY");
  CHECK(altheon_flight_parse("6E203",id,sizeof id)==ALTHEON_FL_CALLSIGN && !strcmp(id,"IGO203"),"airline code with a digit (6E)");
  CHECK(altheon_flight_parse("BA0005",id,sizeof id)==ALTHEON_FL_CALLSIGN && !strcmp(id,"BAW5"),"leading zeros dropped");
  CHECK(altheon_flight_parse("ITY610",id,sizeof id)==ALTHEON_FL_CALLSIGN && !strcmp(id,"ITY610"),"radio callsign kept");
  CHECK(altheon_flight_parse("ACA870",id,sizeof id)==ALTHEON_FL_CALLSIGN,"callsign that looks like hex stays a callsign");
  CHECK(altheon_flight_parse("ei-dtb",id,sizeof id)==ALTHEON_FL_REG && !strcmp(id,"EI-DTB"),"registration EI-DTB");
  CHECK(altheon_flight_parse("N123AB",id,sizeof id)==ALTHEON_FL_REG,"US registration");
  CHECK(altheon_flight_parse("4ca9b6",id,sizeof id)==ALTHEON_FL_HEX && !strcmp(id,"4ca9b6"),"transponder address");
  CHECK(altheon_flight_parse("x",id,sizeof id)==ALTHEON_FL_BAD && altheon_flight_parse("",id,sizeof id)==ALTHEON_FL_BAD,"nonsense refused");
  CHECK(!altheon_flight_url(ALTHEON_FL_CALLSIGN,"ITY610",u,sizeof u) && !strcmp(u,"https://api.adsb.lol/v2/callsign/ITY610"),"lookup URL");
  CHECK(altheon_flight_url(ALTHEON_FL_CALLSIGN,"../admin",u,sizeof u)<0 && altheon_flight_url(ALTHEON_FL_CALLSIGN,"A?b=1",u,sizeof u)<0,"injected paths refused");
  { char *b=altheon_flight_route_body("ITY610",45.1,9.2); cJSON *j=cJSON_Parse(b); cJSON *p=cJSON_GetArrayItem(cJSON_GetObjectItem(j,"planes"),0);
    CHECK(p && !strcmp(cJSON_GetObjectItem(p,"callsign")->valuestring,"ITY610") && cJSON_GetObjectItem(p,"lng"),"route request: callsign + position"); cJSON_Delete(j); free(b); }
  char out[1024];
  const char *A="{\"ac\":[{\"hex\":\"4ca9b6\",\"flight\":\"ITY610  \",\"r\":\"EI-DTB\",\"t\":\"A320\",\"desc\":\"AIRBUS A-320\",\"alt_baro\":36000,\"gs\":450.2,\"track\":92.5,\"baro_rate\":0,\"lat\":45.46421,\"lon\":9.19012,\"seen_pos\":1.2}],\"total\":1}";
  const char *R="[{\"callsign\":\"ITY610\",\"_airport_codes_iata\":\"FCO-JFK\",\"_airports\":[{\"name\":\"Leonardo da Vinci-Fiumicino\",\"location\":\"Rome\"},{\"name\":\"John F Kennedy International\",\"location\":\"New York\"}],\"plausible\":1}]";
  altheon_flight_summary("AZ610",A,R,out,sizeof out);
  cJSON *j=cJSON_Parse(out);
  CHECK(j && cJSON_IsTrue(cJSON_GetObjectItem(j,"found")) && !strcmp(cJSON_GetObjectItem(j,"callsign")->valuestring,"ITY610"),"found, callsign trimmed");
  CHECK(cJSON_GetObjectItem(j,"altitude_m")->valueint==10970 && cJSON_GetObjectItem(j,"speed_kmh")->valueint==833 && !strcmp(cJSON_GetObjectItem(j,"heading")->valuestring,"east") && !strcmp(cJSON_GetObjectItem(j,"status")->valuestring,"cruising"),"altitude in metres, speed in km/h, heading in words");
  CHECK(!strcmp(cJSON_GetObjectItem(j,"route")->valuestring,"FCO-JFK") && strstr(cJSON_GetObjectItem(j,"from")->valuestring,"Rome") && strstr(cJSON_GetObjectItem(j,"to")->valuestring,"New York"),"route: from Rome to New York");
  cJSON_Delete(j);
  altheon_flight_summary("AZ610","{\"ac\":[{\"flight\":\"ITY610\",\"alt_baro\":\"ground\",\"lat\":41.8,\"lon\":12.2}]}",NULL,out,sizeof out);
  CHECK(strstr(out,"on the ground") && !strstr(out,"route"),"on the ground; no route answer = no route");
  altheon_flight_summary("AZ610","{\"ac\":[],\"total\":0}",NULL,out,sizeof out);
  CHECK(strstr(out,"\"found\":false") && strstr(out,"ocean")==NULL && strstr(out,"sea"),"not found explained");
  altheon_flight_summary("AZ610","garbage",NULL,out,sizeof out);
  CHECK(strstr(out,"\"found\":false"),"broken answer handled");
  T_SUMMARY("flight");
}
