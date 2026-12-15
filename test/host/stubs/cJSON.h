#pragma once
#include <stdbool.h>
#include <stddef.h>
typedef struct cJSON { struct cJSON *next,*prev,*child; int type; char *valuestring; int valueint; double valuedouble; char *string; } cJSON;
cJSON *cJSON_Parse(const char*); void cJSON_Delete(cJSON*); char *cJSON_PrintUnformatted(const cJSON*); char *cJSON_Print(const cJSON*);
cJSON *cJSON_ParseWithLength(const char*,size_t);
cJSON *cJSON_GetObjectItem(const cJSON*,const char*); cJSON *cJSON_GetObjectItemCaseSensitive(const cJSON*,const char*);
cJSON *cJSON_GetArrayItem(const cJSON*,int); int cJSON_GetArraySize(const cJSON*);
char *cJSON_GetStringValue(const cJSON*); double cJSON_GetNumberValue(const cJSON*);
bool cJSON_IsTrue(const cJSON*); bool cJSON_IsFalse(const cJSON*); bool cJSON_IsBool(const cJSON*); bool cJSON_IsString(const cJSON*); bool cJSON_IsNumber(const cJSON*); bool cJSON_IsArray(const cJSON*); bool cJSON_IsObject(const cJSON*);
cJSON *cJSON_CreateObject(void); cJSON *cJSON_CreateArray(void); cJSON *cJSON_CreateString(const char*); cJSON *cJSON_CreateNumber(double); cJSON *cJSON_CreateRaw(const char*);
cJSON *cJSON_AddStringToObject(cJSON*,const char*,const char*); cJSON *cJSON_AddNumberToObject(cJSON*,const char*,double);
cJSON *cJSON_AddBoolToObject(cJSON*,const char*,bool); cJSON *cJSON_AddObjectToObject(cJSON*,const char*); cJSON *cJSON_AddArrayToObject(cJSON*,const char*);
cJSON *cJSON_AddRawToObject(cJSON*,const char*,const char*); cJSON *cJSON_AddNullToObject(cJSON*,const char*); cJSON *cJSON_AddTrueToObject(cJSON*,const char*);
bool cJSON_AddItemToArray(cJSON*,cJSON*); bool cJSON_AddItemToObject(cJSON*,const char*,cJSON*); cJSON *cJSON_Duplicate(const cJSON*,bool);
void cJSON_free(void*);
#define cJSON_ArrayForEach(e,a) for(e=(a)?(a)->child:0;e;e=e->next)
void cJSON_DeleteItemFromObject(cJSON*,const char*);
typedef struct { void *(*malloc_fn)(size_t); void (*free_fn)(void *); } cJSON_Hooks; void cJSON_InitHooks(cJSON_Hooks *);
