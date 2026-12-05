// altheon_daily.h — the everyday things people ask a home assistant:
// timers, alarms, reminders, shopping/to-do lists and routines.
// Pure logic and (de)serialisation; the panel keeps them in NVS and rings them.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ALTHEON_DAILY_ITEMS   24
#define ALTHEON_LIST_ITEMS    40
#define ALTHEON_LISTS         6
#define ALTHEON_ROUTINES      12

typedef enum { AD_TIMER = 0, AD_ALARM, AD_REMINDER, AD_ROUTINE } altheon_due_kind_t;

typedef struct {
    int      id;                 // > 0
    altheon_due_kind_t kind;
    time_t   at;                 // next time it goes off (epoch seconds)
    uint8_t  days;               // repeat on weekdays: bit 0 = Sunday ... bit 6 = Saturday; 0 = once
    int      every_min;          // 0, or: alarm/reminder repeats every N minutes (rarely used)
    char     label[96];          // "pasta", "take the bins out", routine name...
    bool     ringing;            // went off, not yet stopped
    int      rings;              // how many times it rang
} altheon_due_t;

typedef struct {
    altheon_due_t item[ALTHEON_DAILY_ITEMS];
    int n, next_id;
} altheon_dues_t;

// Parse a time of day "7:30", "07:30", "19", "7.30" -> minutes since midnight, or -1.
int  altheon_daily_hhmm(const char *s);
// Weekday words -> bit mask ("weekdays", "weekends", "every day", "mon,wed", "lunedì"...). 0 if none.
uint8_t altheon_daily_days(const char *s);
// Next epoch time for a time of day on allowed days, strictly after now (local time).
time_t altheon_daily_next(time_t now, int minutes_of_day, uint8_t days);

int  altheon_dues_add(altheon_dues_t *d, altheon_due_kind_t kind, time_t at, uint8_t days, const char *label);
bool altheon_dues_remove(altheon_dues_t *d, int id);
int  altheon_dues_find(const altheon_dues_t *d, altheon_due_kind_t kind, const char *label);   // id or 0
// Items due at `now`: marks them ringing (repeating ones are rescheduled). Returns count; ids into out.
int  altheon_dues_fire(altheon_dues_t *d, time_t now, int *out_ids, int max);
int  altheon_dues_stop_ringing(altheon_dues_t *d);                 // returns how many stopped
bool altheon_dues_snooze(altheon_dues_t *d, time_t now, int minutes);
altheon_due_t *altheon_dues_get(altheon_dues_t *d, int id);
int  altheon_dues_to_json(const altheon_dues_t *d, char *out, size_t n);
bool altheon_dues_from_json(altheon_dues_t *d, const char *json);
// Human list for the AI: [{"id","kind","label","in_min","at":"HH:MM","days"}]
int  altheon_dues_describe(const altheon_dues_t *d, time_t now, char *out, size_t n);

// ── Lists ("shopping", "to-do", or any name) ─────────────────────────────
typedef struct { char name[24]; char item[ALTHEON_LIST_ITEMS][64]; int n; } altheon_list_t;
typedef struct { altheon_list_t list[ALTHEON_LISTS]; int n; } altheon_lists_t;
altheon_list_t *altheon_lists_get(altheon_lists_t *L, const char *name, bool create);
int  altheon_list_add(altheon_list_t *l, const char *item);       // 1 added, 0 already there, -1 full
bool altheon_list_remove(altheon_list_t *l, const char *item);    // case-insensitive, partial ok
int  altheon_lists_to_json(const altheon_lists_t *L, char *out, size_t n);
bool altheon_lists_from_json(altheon_lists_t *L, const char *json);

// ── Routines: a name and plain steps the AI carries out ("good night") ─────
typedef struct { char name[32]; char steps[400]; } altheon_routine_t;
typedef struct { altheon_routine_t r[ALTHEON_ROUTINES]; int n; } altheon_routines_t;
int  altheon_routine_save(altheon_routines_t *R, const char *name, const char *steps);   // index or -1
altheon_routine_t *altheon_routine_find(altheon_routines_t *R, const char *name);
bool altheon_routine_delete(altheon_routines_t *R, const char *name);
int  altheon_routines_to_json(const altheon_routines_t *R, char *out, size_t n);
bool altheon_routines_from_json(altheon_routines_t *R, const char *json);

#ifdef __cplusplus
}
#endif
