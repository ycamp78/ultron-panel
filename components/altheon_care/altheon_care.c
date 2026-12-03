// altheon_care.c — medication reminders + wellbeing pattern monitoring.
#include "altheon_care.h"

#include <string.h>
#include <stdio.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_log.h"

#define TAG "altheon_care"
#define SIG_LOG 32

typedef struct {
    altheon_med_t med;
    int32_t  last_fired_key;   // yday*2000 + minute, to fire once per slot
    int64_t  pending_until_us; // 0 = no pending ack
    int      reminders_sent;
    bool     used;
} med_rt_t;

typedef struct {
    char person_id[24];
    altheon_care_signal_t type[SIG_LOG];
    int64_t at[SIG_LOG];
    int head, count;
    int64_t last_concern_us;
    bool    concerned_before;
} person_sig_t;

static struct {
    altheon_care_config_t cfg;
    med_rt_t meds[ALTHEON_CARE_MAX_MEDS];
    person_sig_t people[8];
    int n_people;
    TaskHandle_t task;
} K;

static void say(const char *t){ if (K.cfg.speak && t) K.cfg.speak(t, K.cfg.ctx); ESP_LOGI(TAG,"SAY: %s",t?t:""); }
static void alert(const char *ti,const char *b){ if (K.cfg.alert) K.cfg.alert(ti,b,K.cfg.ctx); ESP_LOGW(TAG,"ALERT %s: %s",ti,b); }

static const char *sig_name(altheon_care_signal_t s){
    switch(s){ case CARE_SIG_MISSED_MED:return "missed medication";
        case CARE_SIG_NO_RESPONSE:return "no response"; case CARE_SIG_CONFUSION:return "confused response";
        case CARE_SIG_NO_ACTIVITY:return "no activity"; case CARE_SIG_FALL:return "fall";
        case CARE_SIG_DISTRESS:return "distress"; default:return "signal"; }
}

// --- medication reminders ----------------------------------------------------
static void fire_reminder(med_rt_t *m){
    char line[128];
    snprintf(line,sizeof(line),"Reminder: it's time for your %s.", m->med.label);
    say(line);
    m->pending_until_us = esp_timer_get_time() + (int64_t)K.cfg.ack_window_s*1000000;
    m->reminders_sent = 1;
    ESP_LOGW(TAG,"med reminder: %s for %s", m->med.label, m->med.person_id);
}

static void meds_tick(void){
    time_t now=time(NULL); struct tm lt; localtime_r(&now,&lt);
    int minute = lt.tm_hour*60 + lt.tm_min;
    uint8_t day_bit = 1u << lt.tm_wday;
    int64_t us = esp_timer_get_time();

    for (int i=0;i<ALTHEON_CARE_MAX_MEDS;i++){
        med_rt_t *m=&K.meds[i];
        if (!m->used) continue;

        // due-time check
        if (m->med.days_mask & day_bit) {
            for (int t=0;t<m->med.n_times;t++){
                int32_t key = lt.tm_yday*2000 + m->med.times[t];
                if (minute==m->med.times[t] && m->last_fired_key!=key && m->pending_until_us==0){
                    m->last_fired_key=key; fire_reminder(m);
                }
            }
        }
        // pending ack handling
        if (m->pending_until_us && us >= m->pending_until_us){
            if (m->reminders_sent < 2){
                char line[128];
                snprintf(line,sizeof(line),"Gentle reminder: please take your %s.", m->med.label);
                say(line);
                m->reminders_sent++;
                m->pending_until_us = us + (int64_t)K.cfg.ack_window_s*1000000;
            } else {
                char b[128];
                snprintf(b,sizeof(b),"%s may have missed their %s.", m->med.person_id, m->med.label);
                alert("Possible missed medication", b);
                altheon_care_note_signal(m->med.person_id, CARE_SIG_MISSED_MED, m->med.label);
                m->pending_until_us=0;
            }
        }
    }
}

void altheon_care_ack_med(const char *person_id){
    if (!person_id) return;
    for (int i=0;i<ALTHEON_CARE_MAX_MEDS;i++){
        med_rt_t *m=&K.meds[i];
        if (m->used && m->pending_until_us && strcmp(m->med.person_id,person_id)==0){
            m->pending_until_us=0; m->reminders_sent=0;
            ESP_LOGI(TAG,"%s acknowledged %s", person_id, m->med.label);
        }
    }
    say("Good. Marked as taken.");
}

// --- wellbeing pattern monitoring (NOT diagnosis) ----------------------------
static person_sig_t *person(const char *pid){
    for (int i=0;i<K.n_people;i++) if (strcmp(K.people[i].person_id,pid)==0) return &K.people[i];
    if (K.n_people < (int)(sizeof(K.people)/sizeof(K.people[0]))){
        person_sig_t *p=&K.people[K.n_people++];
        memset(p,0,sizeof(*p)); strncpy(p->person_id,pid,sizeof(p->person_id)-1);
        return p;
    }
    return NULL;
}

static int count_in_window(person_sig_t *p, altheon_care_signal_t s, int64_t now, int64_t win){
    int c=0;
    for (int i=0;i<p->count;i++){
        int idx=(p->head - 1 - i + SIG_LOG) % SIG_LOG;
        if (now - p->at[idx] > win) break;
        if (p->type[idx]==s) c++;
    }
    return c;
}

void altheon_care_note_signal(const char *person_id, altheon_care_signal_t sig, const char *detail){
    if (!person_id || sig>=CARE_SIG_MAX) return;
    person_sig_t *p=person(person_id); if (!p) return;
    int64_t now=esp_timer_get_time();
    p->type[p->head]=sig; p->at[p->head]=now;
    p->head=(p->head+1)%SIG_LOG; if (p->count<SIG_LOG) p->count++;
    ESP_LOGI(TAG,"signal %s for %s (%s)", sig_name(sig), person_id, detail?detail:"");

    int64_t win=(int64_t)K.cfg.window_hours*3600*1000000;
    int missed=count_in_window(p,CARE_SIG_MISSED_MED,now,win);
    int conf  =count_in_window(p,CARE_SIG_CONFUSION,now,win);
    int noresp=count_in_window(p,CARE_SIG_NO_RESPONSE,now,win);
    int falls =count_in_window(p,CARE_SIG_FALL,now,win);

    bool concern = missed>=2 || conf>=3 || noresp>=3 || falls>=1;
    // one concern per window
    if (concern && (!p->concerned_before || now - p->last_concern_us > win)){
        p->last_concern_us=now;
        p->concerned_before=true;
        char b[256];
        snprintf(b,sizeof(b),
            "In the last %uh for %s: %d missed meds, %d confused responses, "
            "%d no-response, %d falls. This is an OBSERVATION, not a diagnosis — "
            "consider a check-up with their doctor.",
            K.cfg.window_hours, person_id, missed, conf, noresp, falls);
        alert("Wellbeing check suggested", b);
    }
}

// --- task + init -------------------------------------------------------------
static void task_fn(void *arg){ (void)arg; for(;;){ meds_tick(); vTaskDelay(pdMS_TO_TICKS(20000)); } }

esp_err_t altheon_care_init(const altheon_care_config_t *cfg){
    memset(&K,0,sizeof(K));
    if (cfg) K.cfg=*cfg;
    if (K.cfg.ack_window_s==0) K.cfg.ack_window_s=600;   // 10 min
    if (K.cfg.window_hours==0) K.cfg.window_hours=24;
    if (xTaskCreate(task_fn,"altheon_care",4096,NULL,4,&K.task)!=pdPASS) return ESP_FAIL;
    ESP_LOGI(TAG,"init ok (ack_window=%us window=%uh)", K.cfg.ack_window_s, K.cfg.window_hours);
    return ESP_OK;
}

esp_err_t altheon_care_add_med(const altheon_med_t *med){
    if (!med) return ESP_ERR_INVALID_ARG;
    for (int i=0;i<ALTHEON_CARE_MAX_MEDS;i++){
        if (!K.meds[i].used){
            memset(&K.meds[i],0,sizeof(K.meds[i]));
            K.meds[i].med=*med; K.meds[i].last_fired_key=-1; K.meds[i].used=true;
            ESP_LOGI(TAG,"med '%s' for %s (%d times/day)", med->label, med->person_id, med->n_times);
            return ESP_OK;
        }
    }
    return ESP_ERR_NO_MEM;
}
