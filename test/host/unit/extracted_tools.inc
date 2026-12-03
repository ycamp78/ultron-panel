static int tool_switch_persona(const char *args,char *out,size_t n,void *u){
    (void)u;
    cJSON *a=cJSON_Parse(args);
    const char *name=cJSON_GetStringValue(cJSON_GetObjectItem(a,"persona"));
    static const struct { const char *k; ultron_persona_id_t id; } MAP[] = {
        {"ultron",ULTRON_PERSONA_ULTRON},{"buddy",ULTRON_PERSONA_BUDDY},
        {"bob",   ULTRON_PERSONA_BOB},  {"faye", ULTRON_PERSONA_FAYE},
        {"maya",  ULTRON_PERSONA_MAYA}, {"cassie",ULTRON_PERSONA_CASSIE},
    };
    if (!name) { snprintf(out,n,"{\"error\":\"no persona specified\"}"); cJSON_Delete(a); return 0; }
    // case-insensitive match
    char lower[32]; int j=0;
    for (;name[j]&&j<31;j++) { lower[j]=(char)((name[j]>='A'&&name[j]<='Z')?name[j]+32:name[j]); }
    lower[j]='\0';
    for (int i=0;i<6;i++) {
        if (!strcmp(lower,MAP[i].k)) {
            ultron_persona_switch(MAP[i].id); // applies style + greets
            snprintf(out,n,"{\"ok\":true,\"persona\":\"%s\"}",MAP[i].k);
            cJSON_Delete(a); return 0;
        }
    }
    snprintf(out,n,"{\"error\":\"unknown persona\",\"known\":\"ultron|buddy|bob|faye|maya|cassie\"}");
    cJSON_Delete(a); return 0;
}

static int tool_switch_language(const char *args,char *out,size_t n,void *u){
    (void)u;
    cJSON *a=cJSON_Parse(args);
    const char *lang=cJSON_GetStringValue(cJSON_GetObjectItem(a,"language"));
    static const struct { const char *k; ultron_lang_id_t id; } LMAP[] = {
        {"english",   ULTRON_LANG_EN},{"en",ULTRON_LANG_EN},
        {"italian",   ULTRON_LANG_IT},{"italiano",ULTRON_LANG_IT},{"it",ULTRON_LANG_IT},
        {"french",    ULTRON_LANG_FR},{"francais",ULTRON_LANG_FR},{"français",ULTRON_LANG_FR},{"fr",ULTRON_LANG_FR},
        {"spanish",   ULTRON_LANG_ES},{"espanol",ULTRON_LANG_ES},{"español",ULTRON_LANG_ES},{"es",ULTRON_LANG_ES},
        {"german",    ULTRON_LANG_DE},{"deutsch",ULTRON_LANG_DE},{"de",ULTRON_LANG_DE},
        {"greek",     ULTRON_LANG_EL},{"el",ULTRON_LANG_EL},
        {"arabic",    ULTRON_LANG_AR},{"ar",ULTRON_LANG_AR},
        {"chinese",   ULTRON_LANG_ZH},{"mandarin",ULTRON_LANG_ZH},{"zh",ULTRON_LANG_ZH},
        {"japanese",  ULTRON_LANG_JA},{"ja",ULTRON_LANG_JA},
        {"portuguese",ULTRON_LANG_PT},{"portugues",ULTRON_LANG_PT},{"português",ULTRON_LANG_PT},{"pt",ULTRON_LANG_PT},
        {"russian",   ULTRON_LANG_RU},{"ru",ULTRON_LANG_RU},
        {"korean",    ULTRON_LANG_KO},{"ko",ULTRON_LANG_KO},
    };
    if (!lang) { snprintf(out,n,"{\"error\":\"no language specified\"}"); cJSON_Delete(a); return 0; }
    char lower[64]; int j=0;
    // "auto" / "detect" -> answer in whatever language each person speaks
    if (!strncmp(lang,"auto",4) || !strcmp(lang,"detect") || !strcmp(lang,"automatic")) {
        ultron_persona_set_auto_language(true);
        snprintf(out,n,"{\"ok\":true,\"language\":\"automatic\"}");
        cJSON_Delete(a); return 0;
    }
    for (;lang[j]&&j<63;j++) { lower[j]=(char)((lang[j]>='A'&&lang[j]<='Z')?lang[j]+32:lang[j]); }
    lower[j]='\0';
    int nmaps=(int)(sizeof(LMAP)/sizeof(LMAP[0]));
    for (int i=0;i<nmaps;i++) {
        if (!strcmp(lower,LMAP[i].k)) {
            esp_err_t e=ultron_persona_set_language(LMAP[i].id);
            const ultron_lang_desc_t *d=ultron_persona_lang_desc(LMAP[i].id);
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
    ultron_freespot_set_enabled(enable);
    snprintf(out,n,"{\"ok\":true,\"freespot\":\"%s\"}", enable?"enabled":"disabled");
    cJSON_Delete(a); return 0;
}