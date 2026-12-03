// altheon_career.h — career assistant: job search by experience, CV + cover letter.
//
// How it works (voice-first, the LLM does the writing):
//   1. "Altheon, help me find a job" -> the agent asks about experience and saves
//      it with career_save_profile (stored per person in NVS, never uploaded
//      except as part of the user's own requests).
//   2. find_jobs -> GET <jobs_url>?what=<role>&where=<city>&lang=<xx>, through
//      the relay (which holds the job-board API keys, not the device).
//   3. The LLM writes the CV and the cover letter from the saved profile ONLY,
//      in the language the user is speaking, tailored to the chosen listing.
//   4. send_career_document -> delivers the text to the USER's own phone/email
//      (comms confirm gate). The 480x480 screen shows a summary, not the doc.
//
// Safety rules enforced here, not just in the prompt:
//   * Altheon never applies to a job or contacts an employer. Documents go to
//     the user only; sending them on is the user's decision.
//   * Children and unknown guests cannot use career tools.
//   * No invented experience: the CV prompt forbids adding anything that is
//     not in the saved profile; missing facts are asked for instead.

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ALTHEON_CAREER_MAX_JOBS 5

typedef struct {
    char person_id[24];
    char name[48];
    char title[64];          // current / last job title
    int  years;              // years of experience
    char skills[256];        // comma-separated
    char experience[512];    // roles, employers, dates, achievements (user's words)
    char education[192];
    char languages[96];      // "Italian (native), English (C1)"
    char location[64];       // where they want to work
    char target_role[64];    // what they are looking for
    char contact[96];        // email/phone to print on the CV (optional)
} altheon_career_profile_t;

typedef struct {
    char title[80];
    char company[64];
    char location[48];
    char salary[32];         // as published, may be empty
    char url[160];
} altheon_job_t;

typedef struct {
    const char *jobs_url;    // relay endpoint, e.g. "https://relay.yourdomain.com/jobs"
    const char *token;       // device token for the relay
} altheon_career_config_t;

esp_err_t altheon_career_init(const altheon_career_config_t *cfg);

// Merge fields from a JSON object {"title":..,"years":..,"skills":..} into the
// person's profile and persist it. Unknown keys are ignored.
esp_err_t altheon_career_update_profile(const char *person_id, const char *json_fields);
esp_err_t altheon_career_get_profile(const char *person_id, altheon_career_profile_t *out);
// Profile as compact JSON for the LLM (truncated safely to fit `n`).
int       altheon_career_profile_json(const char *person_id, char *out, size_t n);
esp_err_t altheon_career_forget(const char *person_id);   // "Altheon, delete my CV data"

// Build the search URL (URL-encoded). Exposed for tests.
int       altheon_career_build_query(const char *base, const char *what, const char *where,
                                    const char *lang, char *out, size_t n);
// Parse the relay's {"results":[{title,company,location,salary,url}...]} reply.
int       altheon_career_parse_jobs(const char *json, altheon_job_t *jobs, int max);
// Search listings; returns count (0..max) or -1 on network/config error.
int       altheon_career_find_jobs(const char *what, const char *where, const char *lang,
                                  altheon_job_t *jobs, int max);

// Writing instructions for the LLM. kind = "cv" or "cover_letter".
// job_title/company may be NULL for a general CV.
const char *altheon_career_writing_rules(const char *kind);

#ifdef __cplusplus
}
#endif
