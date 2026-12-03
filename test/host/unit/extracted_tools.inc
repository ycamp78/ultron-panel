static int tool_switch_persona(const char *args,char *out,size_t n,void *u){
    (void)u;
    cJSON *a=cJSON_Parse(args);
    const char *name=cJSON_GetStringValue(cJSON_GetObjectItem(a,"persona"));
    static const struct { const char *k; altheon_persona_id_t id; } MAP[] = {
        {"altheon",ALTHEON_PERSONA_ALTHEON},{"buddy",ALTHEON_PERSONA_BUDDY},
        {"bob",   ALTHEON_PERSONA_BOB},  {"faye", ALTHEON_PERSONA_FAYE},
        {"maya",  ALTHEON_PERSONA_MAYA}, {"cassie",ALTHEON_PERSONA_CASSIE},
    };
    if (!name) { snprintf(out,n,"{\"error\":\"no persona specified\"}"); cJSON_Delete(a); return 0; }
    // case-insensitive match
    char lower[32]; int j=0;
    for (;name[j]&&j<31;j++) { lower[j]=(char)((name[j]>='A'&&name[j]<='Z')?name[j]+32:name[j]); }
    lower[j]='\0';
    for (int i=0;i<6;i++) {
        if (!strcmp(lower,MAP[i].k)) {
            altheon_persona_switch(MAP[i].id); // applies style + greets
            snprintf(out,n,"{\"ok\":true,\"persona\":\"%s\"}",MAP[i].k);
            cJSON_Delete(a); return 0;
        }
    }
    snprintf(out,n,"{\"error\":\"unknown persona\",\"known\":\"altheon|buddy|bob|faye|maya|cassie\"}");
    cJSON_Delete(a); return 0;
}

static int tool_switch_language(const char *args,char *out,size_t n,void *u){
    (void)u;
    cJSON *a=cJSON_Parse(args);
    const char *lang=cJSON_GetStringValue(cJSON_GetObjectItem(a,"language"));
    static const struct { const char *k; altheon_lang_id_t id; } LMAP[] = {
        {"english",   ALTHEON_LANG_EN},{"en",ALTHEON_LANG_EN},
        {"italian",   ALTHEON_LANG_IT},{"italiano",ALTHEON_LANG_IT},{"it",ALTHEON_LANG_IT},
        {"french",    ALTHEON_LANG_FR},{"francais",ALTHEON_LANG_FR},{"français",ALTHEON_LANG_FR},{"fr",ALTHEON_LANG_FR},
        {"spanish",   ALTHEON_LANG_ES},{"espanol",ALTHEON_LANG_ES},{"español",ALTHEON_LANG_ES},{"es",ALTHEON_LANG_ES},
        {"german",    ALTHEON_LANG_DE},{"deutsch",ALTHEON_LANG_DE},{"de",ALTHEON_LANG_DE},
        {"greek",     ALTHEON_LANG_EL},{"el",ALTHEON_LANG_EL},
        {"arabic",    ALTHEON_LANG_AR},{"ar",ALTHEON_LANG_AR},
        {"chinese",   ALTHEON_LANG_ZH},{"mandarin",ALTHEON_LANG_ZH},{"zh",ALTHEON_LANG_ZH},
        {"japanese",  ALTHEON_LANG_JA},{"ja",ALTHEON_LANG_JA},
        {"portuguese",ALTHEON_LANG_PT},{"portugues",ALTHEON_LANG_PT},{"português",ALTHEON_LANG_PT},{"pt",ALTHEON_LANG_PT},
        {"russian",   ALTHEON_LANG_RU},{"ru",ALTHEON_LANG_RU},
        {"korean",    ALTHEON_LANG_KO},{"ko",ALTHEON_LANG_KO},
    };
    if (!lang) { snprintf(out,n,"{\"error\":\"no language specified\"}"); cJSON_Delete(a); return 0; }
    char lower[64]; int j=0;
    // "auto" / "detect" -> answer in whatever language each person speaks
    if (!strncmp(lang,"auto",4) || !strcmp(lang,"detect") || !strcmp(lang,"automatic")) {
        altheon_persona_set_auto_language(true);
        snprintf(out,n,"{\"ok\":true,\"language\":\"automatic\"}");
        cJSON_Delete(a); return 0;
    }
    for (;lang[j]&&j<63;j++) { lower[j]=(char)((lang[j]>='A'&&lang[j]<='Z')?lang[j]+32:lang[j]); }
    lower[j]='\0';
    int nmaps=(int)(sizeof(LMAP)/sizeof(LMAP[0]));
    for (int i=0;i<nmaps;i++) {
        if (!strcmp(lower,LMAP[i].k)) {
            esp_err_t e=altheon_persona_set_language(LMAP[i].id);
            const altheon_lang_desc_t *d=altheon_persona_lang_desc(LMAP[i].id);
            snprintf(out,n,"{\"ok\":%s,\"language\":\"%s\"}",e==ESP_OK?"true":"false",d->name);
            cJSON_Delete(a); return 0;
        }
    }
    snprintf(out,n,"{\"error\":\"unknown language\"}");
    cJSON_Delete(a); return 0;
}

static int tool_set_freespot(const char *args,char *out,size_t n,void *u){
    (void)u; cJSON *a=cJSON_Parse(args);
    cJSON *en=cJSON_GetObjectItem(a,"enabled");
    bool enable = en ? cJSON_IsTrue(en) : true;
    altheon_freespot_set_enabled(enable);
    snprintf(out,n,"{\"ok\":true,\"freespot\":\"%s\"}", enable?"enabled":"disabled");
    cJSON_Delete(a); return 0;
}