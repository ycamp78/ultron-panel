// In-memory fakes for ESP-IDF so firmware logic runs on the host.
#pragma once
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "esp_err.h"
#include "nvs.h"
#define FK_MAX 128
static struct { char ns[16], key[16]; int type; int32_t i; char s[128]; } FK_NVS[FK_MAX]; static int FK_N;
static const char *FK_NS[8]; static int FK_NSN;
static int fk_find(const char *ns,const char *k){ for(int i=0;i<FK_N;i++) if(!strcmp(FK_NVS[i].ns,ns)&&!strcmp(FK_NVS[i].key,k)) return i; return -1; }
static int fk_slot(const char *ns,const char *k){ int i=fk_find(ns,k); if(i<0){ i=FK_N++; strncpy(FK_NVS[i].ns,ns,15); strncpy(FK_NVS[i].key,k,15);} return i; }
static void fk_nvs_reset(void){ FK_N=0; memset(FK_NVS,0,sizeof FK_NVS); FK_NSN=0; }
esp_err_t nvs_open(const char *ns,nvs_open_mode_t m,nvs_handle_t *h){ (void)m; for(int i=0;i<FK_NSN;i++) if(!strcmp(FK_NS[i],ns)){*h=i;return ESP_OK;} FK_NS[FK_NSN]=ns; *h=FK_NSN++; return ESP_OK; }
void nvs_close(nvs_handle_t h){(void)h;} esp_err_t nvs_commit(nvs_handle_t h){(void)h;return ESP_OK;}
esp_err_t nvs_set_i32(nvs_handle_t h,const char*k,int32_t v){ FK_NVS[fk_slot(FK_NS[h],k)].i=v; return ESP_OK; }
esp_err_t nvs_get_i32(nvs_handle_t h,const char*k,int32_t*v){ int i=fk_find(FK_NS[h],k); if(i<0) return ESP_ERR_NVS_NOT_FOUND; *v=FK_NVS[i].i; return ESP_OK; }
esp_err_t nvs_set_u8(nvs_handle_t h,const char*k,uint8_t v){ return nvs_set_i32(h,k,v); }
esp_err_t nvs_get_u8(nvs_handle_t h,const char*k,uint8_t*v){ int32_t t; esp_err_t e=nvs_get_i32(h,k,&t); if(!e)*v=(uint8_t)t; return e; }
esp_err_t nvs_set_u32(nvs_handle_t h,const char*k,uint32_t v){ return nvs_set_i32(h,k,(int32_t)v); }
esp_err_t nvs_get_u32(nvs_handle_t h,const char*k,uint32_t*v){ int32_t t; esp_err_t e=nvs_get_i32(h,k,&t); if(!e)*v=(uint32_t)t; return e; }
esp_err_t nvs_set_str(nvs_handle_t h,const char*k,const char*v){ strncpy(FK_NVS[fk_slot(FK_NS[h],k)].s,v,127); return ESP_OK; }
esp_err_t nvs_get_str(nvs_handle_t h,const char*k,char*o,size_t*l){ int i=fk_find(FK_NS[h],k); if(i<0) return ESP_ERR_NVS_NOT_FOUND; size_t n=strlen(FK_NVS[i].s)+1; if(!o){*l=n;return ESP_OK;} strncpy(o,FK_NVS[i].s,*l); *l=n; return ESP_OK; }
esp_err_t nvs_erase_key(nvs_handle_t h,const char*k){ int i=fk_find(FK_NS[h],k); if(i>=0) FK_NVS[i].key[0]=0; return ESP_OK; }
esp_err_t nvs_flash_init(void){return ESP_OK;}
// tiny test framework
static int T_PASS, T_FAIL;
#define CHECK(c,msg) do{ if(c){T_PASS++;printf("  PASS  %s\n",msg);} else {T_FAIL++;printf("  FAIL  %s   (%s:%d)\n",msg,__FILE__,__LINE__);} }while(0)
#define T_SUMMARY(name) do{ printf("\n%s: %d passed, %d failed\n",name,T_PASS,T_FAIL); return T_FAIL?1:0; }while(0)
esp_err_t esp_crt_bundle_attach(void *c){ (void)c; return ESP_OK; }
