// Doorstep phrases + decisions.
#include <stdio.h>
#include <string.h>
#include "../../../components/altheon_doorstep/altheon_doorstep.c"
static int ok, bad;
#define CHECK(c, m) do { if (c) ok++; else { bad++; printf("FAIL %s\n", m); } } while (0)
int main(void) {
    // decisions
    CHECK(altheon_door_decide(ALTHEON_DOOR_DOORBELL, ALTHEON_DOOR_AUTO, 0) == ALTHEON_DOOR_GREET, "ringing = visitor even when away");
    CHECK(altheon_door_decide(ALTHEON_DOOR_DOORBELL, ALTHEON_DOOR_GUARD, 1) == ALTHEON_DOOR_GREET, "ringing greeted in guard mode");
    CHECK(altheon_door_decide(ALTHEON_DOOR_STRANGER, ALTHEON_DOOR_AUTO, 1) == ALTHEON_DOOR_GREET, "stranger, someone home -> greet");
    CHECK(altheon_door_decide(ALTHEON_DOOR_STRANGER, ALTHEON_DOOR_AUTO, 0) == ALTHEON_DOOR_WARN, "stranger, nobody home -> warn");
    CHECK(altheon_door_decide(ALTHEON_DOOR_STRANGER, ALTHEON_DOOR_AUTO, -1) == ALTHEON_DOOR_GREET, "unknown -> no false alarm");
    CHECK(altheon_door_decide(ALTHEON_DOOR_STRANGER, ALTHEON_DOOR_GUARD, 1) == ALTHEON_DOOR_WARN, "guard warns");
    CHECK(altheon_door_decide(ALTHEON_DOOR_STRANGER, ALTHEON_DOOR_GREET_ALWAYS, 0) == ALTHEON_DOOR_GREET, "greet mode");
    CHECK(altheon_door_decide(ALTHEON_DOOR_DOORBELL, ALTHEON_DOOR_OFF, 1) == ALTHEON_DOOR_IGNORE, "off");
    CHECK(altheon_door_mode_from_str("guard") == ALTHEON_DOOR_GUARD && altheon_door_mode_from_str("x") == ALTHEON_DOOR_AUTO, "mode parse");
    // every language has every phrase, with the right placeholders
    for (size_t i = 0; i < NL; i++) {
        for (int t = 0; t < ALTHEON_DT_MAX; t++) CHECK(L[i].t[t] && strlen(L[i].t[t]) > 10, L[i].lang);
        CHECK(strstr(L[i].t[ALTHEON_DT_OWNER_VISITOR], "{c}") && strstr(L[i].t[ALTHEON_DT_OWNER_VISITOR], "{h}"), "visitor placeholders");
        CHECK(strstr(L[i].t[ALTHEON_DT_OWNER_SILENT], "{c}") && strstr(L[i].t[ALTHEON_DT_OWNER_INTRUDER], "{c}"), "camera placeholder");
        CHECK(!strstr(L[i].t[ALTHEON_DT_WARN_OWNER], L[i].t[ALTHEON_DT_WARN_SECURITY]), "owner-only warning differs");
    }
    CHECK(NL == 12, "12 languages");
    CHECK(strstr(altheon_door_text("it-IT", ALTHEON_DT_GREET_RANG), "Grazie per aver suonato") != NULL, "italian greeting");
    CHECK(altheon_door_text("xx", ALTHEON_DT_RETRY) == L[0].t[ALTHEON_DT_RETRY], "fallback english");
    // honest warning: security named only when a security contact exists
    char w[900];
    CHECK(!altheon_door_warning(w, sizeof w, "en", 0) && !strstr(w, "security"), "no security claim without contact");
    CHECK(!altheon_door_warning(w, sizeof w, "en", 1) && strstr(w, "security and the owner"), "security when set");
    CHECK(!altheon_door_warning(w, sizeof w, "it", 1) && strstr(w, "Attenzione") && strstr(w, "Warning."), "home language + english");
    CHECK(!strstr(w, "police") && !strstr(w, "polizia"), "never claims police");
    CHECK(altheon_door_warning(w, 20, "it", 1) == -1, "warning too small");
    // owner message
    char m[300];
    CHECK(!altheon_door_owner_msg(m, sizeof m, "en", ALTHEON_DT_OWNER_VISITOR, "cam_door", "Parcel\nfor Marco") &&
          !strcmp(m, "Altheon: visitor at cam_door. They said: \"Parcel for Marco\""), m);
    CHECK(!altheon_door_owner_msg(m, sizeof m, "it", ALTHEON_DT_OWNER_INTRUDER, "cam_garden", NULL) && strstr(m, "cam_garden"), "intruder msg");
    CHECK(altheon_door_owner_msg(m, sizeof m, "en", ALTHEON_DT_RETRY, "c", "") == -1, "only owner texts");
    CHECK(altheon_door_owner_msg(m, 16, "en", ALTHEON_DT_OWNER_SILENT, "cam_door", "") == -1, "owner msg too small");
    // request body
    char b[400];
    CHECK(!altheon_door_say_body(b, sizeof b, "cam_door", "Say \"hi\"\n", "it", 8) &&
          !strcmp(b, "{\"camera\":\"cam_door\",\"lang\":\"it\",\"text\":\"Say \\\"hi\\\"\\u000a\",\"listen_s\":8}"), b);
    CHECK(!altheon_door_say_body(b, sizeof b, "cam_door", "x", NULL, 0) && strstr(b, "\"lang\":\"en\"") && !strstr(b, "listen_s"), "say body");
    CHECK(altheon_door_say_body(b, sizeof b, "cam\"door", "x", "en", 0) == -1, "camera id checked");
    CHECK(altheon_door_say_body(b, sizeof b, "cam", "x", "e\"n", 0) == -1, "lang checked");
    printf("doorstep: %d passed, %d failed\n", ok, bad);
    return bad != 0;
}
