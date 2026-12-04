// altheon_lesson.c — lesson plans: prompt, parsing, quiz speech.
#include "altheon_lesson.h"
#include <stdio.h>
#include <string.h>
#include "cJSON.h"

int altheon_lesson_plan_prompt(char *out, size_t n, const char *teacher, const char *topic,
                               const char *audience, int minutes, bool quiz, const char *language) {
    if (!out || !n || !topic || !*topic) return -1;
    if (minutes < 2) minutes = 2;
    if (minutes > 20) minutes = 20;
    int steps = minutes < 4 ? 3 : minutes / 2 > ALTHEON_LESSON_STEPS ? ALTHEON_LESSON_STEPS : minutes / 2;
    int w = snprintf(out, n,
        "You are %s, a warm, clear and accurate teacher giving a short spoken lesson on a big screen. "
        "Topic: %s. Students: %s. Language: %s (all text in that language).\n"
        "Return ONLY JSON, no prose: {\"title\":\"...\",\"steps\":[{\"title\":\"...\",\"points\":[\"...\"],\"say\":\"...\"}],"
        "\"quiz\":[{\"question\":\"...\",\"options\":[\"...\",\"...\",\"...\",\"...\"],\"answer\":0,\"explain\":\"...\"}],\"wrap\":\"...\"}.\n"
        "%d steps; each has a short slide title, 2 to 4 short bullet points (max 12 words each) and 'say': what you say aloud, "
        "3 to 5 friendly sentences that explain, with one concrete example. %s"
        "'wrap': 2 sentences that sum up and encourage. Be correct; if something is uncertain, say so. "
        "Students may be children: age-appropriate, kind, no personal questions, nothing unsafe.",
        teacher && *teacher ? teacher : "Altheon", topic, audience && *audience ? audience : "a general audience",
        language && *language ? language : "English", steps,
        quiz ? "Then 3 quiz questions with 4 options each, 'answer' = index of the right one, 'explain' = one sentence. "
             : "\"quiz\": []. ");
    return (w < 0 || (size_t)w >= n) ? -1 : 0;
}

static void cp(char *dst, size_t n, const cJSON *v) {
    const char *s = cJSON_GetStringValue(v);
    snprintf(dst, n, "%s", s ? s : "");
}

bool altheon_lesson_parse(const char *json, altheon_lesson_t *L) {
    if (!json || !L) return false;
    memset(L, 0, sizeof *L);
    const char *a = strchr(json, '{'), *b = strrchr(json, '}');      // skip ```json fences or chatter
    if (!a || !b || b < a) return false;
    cJSON *r = cJSON_ParseWithLength(a, (size_t)(b - a + 1));
    if (!r) return false;
    cp(L->title, sizeof L->title, cJSON_GetObjectItem(r, "title"));
    cJSON *it;
    cJSON_ArrayForEach(it, cJSON_GetObjectItem(r, "steps")) {
        if (L->n_steps >= ALTHEON_LESSON_STEPS) break;
        altheon_lesson_step_t *s = &L->step[L->n_steps];
        cp(s->title, sizeof s->title, cJSON_GetObjectItem(it, "title"));
        cp(s->say, sizeof s->say, cJSON_GetObjectItem(it, "say"));
        cJSON *p;
        cJSON_ArrayForEach(p, cJSON_GetObjectItem(it, "points"))
            if (s->n_points < ALTHEON_LESSON_POINTS && cJSON_IsString(p)) cp(s->points[s->n_points++], sizeof s->points[0], p);
        if (s->title[0] && s->say[0]) L->n_steps++;
    }
    cJSON_ArrayForEach(it, cJSON_GetObjectItem(r, "quiz")) {
        if (L->n_quiz >= ALTHEON_LESSON_QUIZ) break;
        altheon_lesson_quiz_t *q = &L->quiz[L->n_quiz];
        memset(q, 0, sizeof *q);
        cp(q->question, sizeof q->question, cJSON_GetObjectItem(it, "question"));
        cp(q->explain, sizeof q->explain, cJSON_GetObjectItem(it, "explain"));
        cJSON *o;
        cJSON_ArrayForEach(o, cJSON_GetObjectItem(it, "options"))
            if (q->n_options < 4 && cJSON_IsString(o)) cp(q->options[q->n_options++], sizeof q->options[0], o);
        cJSON *ans = cJSON_GetObjectItem(it, "answer");
        q->answer = cJSON_IsNumber(ans) ? ans->valueint : -1;
        if (q->question[0] && q->n_options >= 2 && q->answer >= 0 && q->answer < q->n_options) L->n_quiz++;
    }
    cp(L->wrap, sizeof L->wrap, cJSON_GetObjectItem(r, "wrap"));
    cJSON_Delete(r);
    return L->n_steps > 0;
}

int altheon_lesson_quiz_speech(const altheon_lesson_quiz_t *q, int number, char *out, size_t n) {
    if (!q || !out || !n) return -1;
    int o = snprintf(out, n, "%d. %s", number, q->question);
    for (int i = 0; i < q->n_options && o > 0 && (size_t)o < n; i++)
        o += snprintf(out + o, n - (size_t)o, " %c: %s.", "ABCD"[i], q->options[i]);
    return (o < 0 || (size_t)o >= n) ? -1 : 0;
}
