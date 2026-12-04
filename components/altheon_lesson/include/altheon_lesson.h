// altheon_lesson.h — lessons for students on any screen (projector, smart TV,
// tablet, phone): the AI writes a lesson plan as JSON; this turns it into
// slides, narration and a quiz. Pure: no network.
#pragma once
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ALTHEON_LESSON_STEPS   12
#define ALTHEON_LESSON_POINTS  5
#define ALTHEON_LESSON_QUIZ    5

typedef struct {
    char title[96];
    char points[ALTHEON_LESSON_POINTS][160];
    int  n_points;
    char say[900];                  // what the teacher says on this slide
} altheon_lesson_step_t;

typedef struct {
    char question[200];
    char options[4][120];
    int  n_options;
    int  answer;                    // index of the right option
    char explain[240];
} altheon_lesson_quiz_t;

typedef struct {
    char title[120];
    altheon_lesson_step_t step[ALTHEON_LESSON_STEPS];
    int  n_steps;
    altheon_lesson_quiz_t quiz[ALTHEON_LESSON_QUIZ];
    int  n_quiz;
    char wrap[600];                 // closing words
} altheon_lesson_t;

// System prompt asking for a lesson plan as JSON (teacher = the character's name).
int  altheon_lesson_plan_prompt(char *out, size_t n, const char *teacher, const char *topic,
                                const char *audience, int minutes, bool quiz, const char *language);
// Parse the model's reply (code fences tolerated). false if unusable.
bool altheon_lesson_parse(const char *json, altheon_lesson_t *out);
// The quiz question as spoken: "Question 1. ...  A: ...  B: ..."
int  altheon_lesson_quiz_speech(const altheon_lesson_quiz_t *q, int number, char *out, size_t n);

#ifdef __cplusplus
}
#endif
