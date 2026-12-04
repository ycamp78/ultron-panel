// Lesson plans: prompt, parsing, quiz speech.
#include <stdio.h>
#include <string.h>
#include "../../../components/altheon_lesson/altheon_lesson.c"
static int ok, bad;
#define CHECK(c, m) do { if (c) ok++; else { bad++; printf("FAIL %s\n", m); } } while (0)
int main(void) {
    char p[2400];
    CHECK(!altheon_lesson_plan_prompt(p, sizeof p, "Buddy", "volcanoes", "10-year-olds", 6, true, "Italian")
          && strstr(p, "volcanoes") && strstr(p, "Italian") && strstr(p, "3 steps") && strstr(p, "3 quiz"), "prompt");
    CHECK(strstr(p, "children") != NULL, "prompt keeps it safe for children");
    CHECK(!altheon_lesson_plan_prompt(p, sizeof p, NULL, "fractions", NULL, 99, false, NULL) && strstr(p, "10 steps") && strstr(p, "\"quiz\": []"), "minutes capped, no quiz");
    CHECK(altheon_lesson_plan_prompt(p, sizeof p, "x", "", "y", 5, true, "en") == -1, "topic required");
    static altheon_lesson_t L;
    const char *js = "Sure! ```json\n{\"title\":\"Volcanoes\",\"steps\":[{\"title\":\"What is a volcano?\",\"points\":[\"An opening in the crust\",\"Magma rises\"],\"say\":\"A volcano is...\"},"
                     "{\"title\":\"no say\",\"points\":[]},{\"title\":\"Eruptions\",\"points\":[\"a\",\"b\",\"c\",\"d\",\"e\",\"f\"],\"say\":\"Boom.\"}],"
                     "\"quiz\":[{\"question\":\"Where does magma come from?\",\"options\":[\"Clouds\",\"Inside the Earth\",\"The sea\",\"Space\"],\"answer\":1,\"explain\":\"It forms deep below.\"},"
                     "{\"question\":\"bad\",\"options\":[\"x\",\"y\"],\"answer\":5}],\"wrap\":\"Well done!\"}\n```";
    CHECK(altheon_lesson_parse(js, &L), "parse with code fences");
    CHECK(L.n_steps == 2 && !strcmp(L.step[0].title, "What is a volcano?") && L.step[0].n_points == 2, "steps without speech dropped");
    CHECK(L.step[1].n_points == ALTHEON_LESSON_POINTS, "points capped");
    CHECK(L.n_quiz == 1 && L.quiz[0].answer == 1 && L.quiz[0].n_options == 4, "invalid quiz answer dropped");
    CHECK(!strcmp(L.wrap, "Well done!") && !strcmp(L.title, "Volcanoes"), "title and wrap");
    char q[600];
    CHECK(!altheon_lesson_quiz_speech(&L.quiz[0], 1, q, sizeof q) && strstr(q, "1. Where") && strstr(q, "B: Inside the Earth."), "quiz speech");
    CHECK(!altheon_lesson_parse("no json here", &L) && !altheon_lesson_parse("{\"steps\":[]}", &L) && !altheon_lesson_parse(NULL, &L), "unusable plans refused");
    printf("lesson: %d passed, %d failed\n", ok, bad);
    return bad != 0;
}
