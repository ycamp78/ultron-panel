#pragma once
#include "lvgl.h"
#include "esp_err.h"
typedef struct{ int task_priority,task_stack,task_affinity,task_max_sleep_ms,timer_period_ms;} lvgl_port_cfg_t;
#define ESP_LVGL_PORT_INIT_CONFIG() {4,6144,-1,500,5}
typedef struct{ void *io_handle,*panel_handle; uint32_t buffer_size; bool double_buffer; uint32_t hres,vres; bool monochrome; struct{bool swap_xy,mirror_x,mirror_y;} rotation; struct{unsigned buff_dma:1, buff_spiram:1, sw_rotate:1;} flags;} lvgl_port_display_cfg_t;
typedef struct{ lv_disp_t *disp; void *handle;} lvgl_port_touch_cfg_t;
lv_disp_t *lvgl_port_add_disp(const lvgl_port_display_cfg_t*); void *lvgl_port_add_touch(const lvgl_port_touch_cfg_t*);
