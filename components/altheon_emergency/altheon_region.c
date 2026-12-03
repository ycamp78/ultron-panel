// altheon_region.c — regional emergency numbers + AI-calling policy.
// Numbers: general / medical / police / fire. Verify with local authorities.
#include "altheon_region.h"
#include <string.h>
#include <ctype.h>

#define R(code, name, g, m, p, f, note) \
    { code, name, { .general = g, .medical = m, .police = p, .fire = f }, false, true, note }

static const altheon_region_policy_t REGIONS[] = {
    // Europe
    R("EU", "European Union (generic)", "112", "112", "112", "112", "112 works in every EU country"),
    R("IT", "Italy",          "112", "118", "113", "115", "NUE 112 being rolled out nationwide"),
    R("DE", "Germany",        "112", "112", "110", "112", ""),
    R("FR", "France",         "112", "15",  "17",  "18",  "114 by SMS for deaf callers"),
    R("ES", "Spain",          "112", "061", "091", "080", "regional numbers vary"),
    R("PT", "Portugal",       "112", "112", "112", "112", ""),
    R("GR", "Greece",         "112", "166", "100", "199", ""),
    R("GB", "United Kingdom", "999", "999", "999", "999", "112 also works"),
    // North America
    R("US", "United States",  "911", "911", "911", "911", "text-to-911 where available"),
    R("CA", "Canada",         "911", "911", "911", "911", ""),
    R("MX", "Mexico",         "911", "911", "911", "911", ""),
    // China
    R("CN", "China",          "110", "120", "110", "119", "122 traffic accidents"),
    // South America
    R("BR", "Brazil",         "190", "192", "190", "193", "SAMU 192, Bombeiros 193"),
    R("AR", "Argentina",      "911", "107", "101", "100", "911 in most provinces"),
    R("CL", "Chile",          "131", "131", "133", "132", ""),
    R("CO", "Colombia",       "123", "123", "123", "123", ""),
    R("PE", "Peru",           "105", "106", "105", "116", ""),
};
#define N_REGIONS ((int)(sizeof REGIONS / sizeof REGIONS[0]))

const altheon_region_policy_t *altheon_region_policy(const char *code) {
    if (code) {
        for (int i = 0; i < N_REGIONS; i++) {
            if ((toupper((unsigned char)code[0]) == REGIONS[i].code[0]) &&
                (toupper((unsigned char)code[1]) == REGIONS[i].code[1]) && code[2] == '\0')
                return &REGIONS[i];
        }
    }
    return &REGIONS[0];
}
int altheon_region_count(void) { return N_REGIONS; }
const altheon_region_policy_t *altheon_region_at(int i) {
    return (i >= 0 && i < N_REGIONS) ? &REGIONS[i] : NULL;
}

bool altheon_is_emergency_number(const char *number) {
    if (!number) return false;
    char d[24]; int n = 0;
    for (const char *p = number; *p && n < 23; p++) if (isdigit((unsigned char)*p)) d[n++] = *p;
    d[n] = '\0';
    if (n == 0 || n > 4) return false;                    // all emergency short codes are 2-4 digits
    for (int i = 0; i < N_REGIONS; i++) {
        const altheon_region_numbers_t *x = &REGIONS[i].numbers;
        if (!strcmp(d, x->general) || !strcmp(d, x->medical) ||
            !strcmp(d, x->police)  || !strcmp(d, x->fire)) return true;
    }
    // other well-known short emergency/crisis codes
    static const char *extra[] = { "000", "911", "999", "112", "122", "114", "118", NULL };
    for (int i = 0; extra[i]; i++) if (!strcmp(d, extra[i])) return true;
    return false;
}
