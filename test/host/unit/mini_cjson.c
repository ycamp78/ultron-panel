// Small but real recursive JSON parser implementing the cJSON subset the firmware uses.
#include "cJSON.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdio.h>
enum{T_FALSE=1,T_TRUE=2,T_NULL=4,T_NUM=8,T_STR=16,T_ARR=32,T_OBJ=64};
static const char *ws(const char *p){while(p&&isspace((unsigned char)*p))p++;return p;}
static const char *pstr(const char *p,char **out){ // p at '"'
  size_t cap=strlen(p)+1; char *o=malloc(cap),*w=o; p++;
  while(*p&&*p!='"'){ if(*p=='\\'){p++; switch(*p){case 'n':*w++='\n';break;case 't':*w++='\t';break;case 'r':*w++='\r';break;case 'b':*w++='\b';break;case 'f':*w++='\f';break;
      case 'u':{unsigned v=0;sscanf(p+1,"%4x",&v);p+=4; if(v<0x80)*w++=(char)v; else if(v<0x800){*w++=(char)(0xC0|v>>6);*w++=(char)(0x80|(v&63));} else {*w++=(char)(0xE0|v>>12);*w++=(char)(0x80|((v>>6)&63));*w++=(char)(0x80|(v&63));} break;}
      default:*w++=*p;} p++; } else *w++=*p++; }
  *w=0; *out=o; return *p=='"'?p+1:NULL; }
static const char *pval(const char *p,cJSON *it);
static const char *pval(const char *p,cJSON *it){ p=ws(p); if(!p||!*p) return NULL;
  if(*p=='"'){it->type=T_STR;return pstr(p,&it->valuestring);}
  if(*p=='{'||*p=='['){ int obj=*p=='{'; it->type=obj?T_OBJ:T_ARR; p=ws(p+1); cJSON **tail=&it->child;
    if(*p==(obj?'}':']')) return p+1;
    for(;;){ cJSON *c=calloc(1,sizeof(cJSON)); *tail=c; tail=&c->next; if(obj){ p=ws(p); if(*p!='"') return NULL; p=pstr(p,&c->string); p=ws(p); if(!p||*p!=':') return NULL; p++; }
      p=pval(p,c); if(!p) return NULL; p=ws(p);
      if(*p==',') {p++;continue;} if(*p==(obj?'}':']')) return p+1; return NULL; } }
  if(!strncmp(p,"true",4)){it->type=T_TRUE;it->valueint=1;return p+4;}
  if(!strncmp(p,"false",5)){it->type=T_FALSE;return p+5;}
  if(!strncmp(p,"null",4)){it->type=T_NULL;return p+4;}
  char *e; it->valuedouble=strtod(p,&e); if(e==p) return NULL; it->valueint=(int)it->valuedouble; it->type=T_NUM; return e; }
cJSON *cJSON_Parse(const char *s){ if(!s) return NULL; cJSON *r=calloc(1,sizeof(cJSON)); if(!pval(s,r)){cJSON_Delete(r);return NULL;} return r; }
void cJSON_Delete(cJSON *c){ while(c){ cJSON *n=c->next; cJSON_Delete(c->child); free(c->string); free(c->valuestring); free(c); c=n; } }
cJSON *cJSON_GetObjectItem(const cJSON *o,const char *k){ if(!o||o->type!=T_OBJ) return NULL; for(cJSON*c=o->child;c;c=c->next) if(c->string&&!strcmp(c->string,k)) return c; return NULL; }
char *cJSON_GetStringValue(const cJSON *c){ return (c&&c->type==T_STR)?c->valuestring:NULL; }
bool cJSON_IsTrue(const cJSON *c){ return c&&c->type==T_TRUE; }
bool cJSON_IsNumber(const cJSON *c){ return c&&c->type==T_NUM; }
bool cJSON_IsArray(const cJSON *c){ return c&&c->type==T_ARR; }
bool cJSON_IsObject(const cJSON *c){ return c&&c->type==T_OBJ; }
bool cJSON_IsString(const cJSON *c){ return c&&c->type==T_STR; }
int cJSON_GetArraySize(const cJSON *a){ int n=0; if(a) for(cJSON*c=a->child;c;c=c->next) n++; return n; }
cJSON *cJSON_GetArrayItem(const cJSON *a,int i){ if(!a) return NULL; for(cJSON*c=a->child;c;c=c->next) if(i--==0) return c; return NULL; }
// ---- writer subset ----
static cJSON *mk(int t){cJSON *c=calloc(1,sizeof(cJSON));c->type=t;return c;}
cJSON *cJSON_CreateObject(void){return mk(T_OBJ);} cJSON *cJSON_CreateArray(void){return mk(T_ARR);}
cJSON *cJSON_CreateString(const char*s){cJSON*c=mk(T_STR);c->valuestring=strdup(s?s:"");return c;}
cJSON *cJSON_CreateNumber(double d){cJSON*c=mk(T_NUM);c->valuedouble=d;c->valueint=(int)d;return c;}
static void append(cJSON *p,cJSON *c){cJSON **t=&p->child;while(*t)t=&(*t)->next;*t=c;}
bool cJSON_AddItemToArray(cJSON*a,cJSON*i){if(!a||!i)return false;append(a,i);return true;}
bool cJSON_AddItemToObject(cJSON*o,const char*k,cJSON*i){if(!o||!i)return false;i->string=strdup(k);append(o,i);return true;}
cJSON *cJSON_AddStringToObject(cJSON*o,const char*k,const char*v){cJSON*c=cJSON_CreateString(v);cJSON_AddItemToObject(o,k,c);return c;}
cJSON *cJSON_AddNumberToObject(cJSON*o,const char*k,double v){cJSON*c=cJSON_CreateNumber(v);cJSON_AddItemToObject(o,k,c);return c;}
cJSON *cJSON_AddArrayToObject(cJSON*o,const char*k){cJSON*c=cJSON_CreateArray();cJSON_AddItemToObject(o,k,c);return c;}
cJSON *cJSON_AddObjectToObject(cJSON*o,const char*k){cJSON*c=cJSON_CreateObject();cJSON_AddItemToObject(o,k,c);return c;}
typedef struct{char*b;size_t n,cap;}sb;
static void put(sb*s,const char*t,size_t l){if(s->n+l+1>s->cap){s->cap=(s->n+l+1)*2;s->b=realloc(s->b,s->cap);}memcpy(s->b+s->n,t,l);s->n+=l;s->b[s->n]=0;}
static void puts_(sb*s,const char*t){put(s,t,strlen(t));}
static void pstr_(sb*s,const char*v){puts_(s,"\"");for(const unsigned char*p=(const unsigned char*)v;*p;p++){char e[8];if(*p=='"'||*p=='\\'){e[0]='\\';e[1]=*p;put(s,e,2);}else if(*p=='\n')puts_(s,"\\n");else if(*p<0x20){snprintf(e,8,"\\u%04x",*p);puts_(s,e);}else put(s,(const char*)p,1);}puts_(s,"\"");}
static void pr(sb*s,const cJSON*c){char t[32];switch(c->type){case T_STR:pstr_(s,c->valuestring);break;case T_NUM:snprintf(t,32,"%g",c->valuedouble);puts_(s,t);break;case T_TRUE:puts_(s,"true");break;case T_FALSE:puts_(s,"false");break;case T_NULL:puts_(s,"null");break;
 default:{int o=c->type==T_OBJ;puts_(s,o?"{":"[");for(cJSON*x=c->child;x;x=x->next){if(x!=c->child)puts_(s,",");if(o){pstr_(s,x->string);puts_(s,":");}pr(s,x);}puts_(s,o?"}":"]");}}}
char *cJSON_PrintUnformatted(const cJSON*c){sb s={0};if(!c)return NULL;pr(&s,c);return s.b;}
void cJSON_free(void*p){free(p);}
cJSON *cJSON_ParseWithLength(const char *s,size_t n){ if(!s) return NULL; char *b=malloc(n+1); if(!b) return NULL; memcpy(b,s,n); b[n]=0; cJSON *r=cJSON_Parse(b); free(b); return r; }
cJSON *cJSON_AddBoolToObject(cJSON*o,const char*k,bool b){cJSON*c=mk(b?T_TRUE:T_FALSE);cJSON_AddItemToObject(o,k,c);return c;}
void cJSON_DeleteItemFromObject(cJSON *o,const char *k){ if(!o) return; for(cJSON **t=&o->child;*t;t=&(*t)->next) if((*t)->string&&!strcmp((*t)->string,k)){ cJSON *d=*t; *t=d->next; d->next=NULL; cJSON_Delete(d); return; } }
cJSON *cJSON_AddNullToObject(cJSON*o,const char*k){ cJSON*c=mk(T_NULL); cJSON_AddItemToObject(o,k,c); return c; }
