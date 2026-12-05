// Timers, alarms, reminders, lists, routines.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../components/altheon_daily/altheon_daily.c"
static int ok, bad;
#define CHECK(c, m) do { if (c) ok++; else { bad++; printf("FAIL %s\n", m); } } while (0)
int main(void) {
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1); tzset();
    CHECK(altheon_daily_hhmm("7:30") == 450 && altheon_daily_hhmm("07.05") == 425 && altheon_daily_hhmm("19") == 1140, "times");
    CHECK(altheon_daily_hhmm("7pm") == 1140 && altheon_daily_hhmm("12am") == 0 && altheon_daily_hhmm("25:00") == -1 && altheon_daily_hhmm("x") == -1, "am/pm and bad times");
    CHECK(altheon_daily_days("weekdays") == 0x3E && altheon_daily_days("every day") == 0x7F && altheon_daily_days("lunedì e mercoledì") == 0x0A
          && altheon_daily_days("") == 0, "weekday words");
    // Friday 2026-12-04 18:00 Rome = 17:00 UTC
    struct tm t0 = { .tm_year = 126, .tm_mon = 11, .tm_mday = 4, .tm_hour = 18, .tm_isdst = -1 };
    time_t now = mktime(&t0);
    time_t a = altheon_daily_next(now, 7 * 60, 0); struct tm r; localtime_r(&a, &r);
    CHECK(r.tm_mday == 5 && r.tm_hour == 7, "7:00 once -> tomorrow morning");
    a = altheon_daily_next(now, 7 * 60, 0x3E); localtime_r(&a, &r);
    CHECK(r.tm_mday == 7 && r.tm_wday == 1, "weekdays from Friday evening -> Monday");
    a = altheon_daily_next(now, 19 * 60, 0); localtime_r(&a, &r);
    CHECK(r.tm_mday == 4 && r.tm_hour == 19, "later today");

    static altheon_dues_t D; memset(&D, 0, sizeof D);
    int t = altheon_dues_add(&D, AD_TIMER, now + 600, 0, "pasta");
    int al = altheon_dues_add(&D, AD_ALARM, altheon_daily_next(now, 7 * 60, 0x3E), 0x3E, "work");
    CHECK(t == 1 && al == 2 && altheon_dues_find(&D, AD_TIMER, "PASTA") == 1, "add and find");
    int ids[4];
    CHECK(altheon_dues_fire(&D, now + 300, ids, 4) == 0, "nothing due yet");
    CHECK(altheon_dues_fire(&D, now + 601, ids, 4) == 1 && ids[0] == t && altheon_dues_get(&D, t)->ringing, "timer goes off");
    CHECK(altheon_dues_fire(&D, now + 602, ids, 4) == 0, "fires once");
    CHECK(altheon_dues_stop_ringing(&D) == 1 && !altheon_dues_get(&D, t), "stop removes a one-off");
    time_t mon = altheon_dues_get(&D, al)->at;
    CHECK(altheon_dues_fire(&D, mon + 1, ids, 4) == 1 && altheon_dues_get(&D, al)->at > mon, "repeating alarm rescheduled");
    CHECK(altheon_dues_snooze(&D, mon + 1, 9) && D.n == 2 && !altheon_dues_get(&D, al)->ringing, "snooze keeps the repeat and adds a one-off");
    char js[2048];
    CHECK(!altheon_dues_to_json(&D, js, sizeof js), "save");
    static altheon_dues_t E; CHECK(altheon_dues_from_json(&E, js) && E.n == 2 && E.item[0].days == 0x3E, "load");
    CHECK(!altheon_dues_describe(&E, mon, js, sizeof js) && strstr(js, "\"kind\":\"alarm\"") && strstr(js, "\"at\":\"07:00\""), "describe");

    static altheon_lists_t L; memset(&L, 0, sizeof L);
    altheon_list_t *s = altheon_lists_get(&L, "Spesa", true);
    CHECK(s && !strcmp(s->name, "shopping"), "spesa = shopping list");
    CHECK(altheon_list_add(s, "milk") == 1 && altheon_list_add(s, "Milk ") == 0 && altheon_list_add(s, "eggs") == 1, "add without duplicates");
    CHECK(altheon_list_remove(s, "egg") && s->n == 1 && !altheon_list_remove(s, "bread"), "remove, partial ok");
    altheon_list_add(altheon_lists_get(&L, "to do", true), "call the plumber");
    CHECK(!altheon_lists_to_json(&L, js, sizeof js) && strstr(js, "\"to-do\""), "lists save");
    static altheon_lists_t M; CHECK(altheon_lists_from_json(&M, js) && M.n == 2 && altheon_lists_get(&M, "shopping", false)->n == 1, "lists load");

    static altheon_routines_t R; memset(&R, 0, sizeof R);
    CHECK(altheon_routine_save(&R, "good night", "turn off all lights; set living room to 18; lock reminder") == 0, "routine saved");
    CHECK(altheon_routine_save(&R, "Good Night", "lights off") == 0 && R.n == 1 && !strcmp(R.r[0].steps, "lights off"), "routine replaced");
    CHECK(!altheon_routines_to_json(&R, js, sizeof js), "routines save");
    static altheon_routines_t S; CHECK(altheon_routines_from_json(&S, js) && altheon_routine_find(&S, "GOOD NIGHT"), "routines load");
    CHECK(altheon_routine_delete(&S, "good night") && S.n == 0, "routine deleted");
    printf("daily: %d passed, %d failed\n", ok, bad);
    return bad != 0;
}
