#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef void * TaskHandle_t; typedef void * QueueHandle_t; typedef void * SemaphoreHandle_t;
typedef void * EventGroupHandle_t; typedef void * TimerHandle_t;
typedef uint32_t TickType_t; typedef int BaseType_t; typedef unsigned UBaseType_t; typedef uint32_t EventBits_t;
#define pdMS_TO_TICKS(x) ((TickType_t)(x))
#define portMAX_DELAY 0xffffffffu
#define portTICK_PERIOD_MS 1
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define tskIDLE_PRIORITY 0
#define configMAX_PRIORITIES 25
typedef void (*TaskFunction_t)(void*);
BaseType_t xTaskCreate(TaskFunction_t,const char*,uint32_t,void*,UBaseType_t,TaskHandle_t*);
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t,const char*,uint32_t,void*,UBaseType_t,TaskHandle_t*,BaseType_t);
void vTaskDelay(TickType_t); void vTaskDelete(TaskHandle_t); TickType_t xTaskGetTickCount(void);
QueueHandle_t xQueueCreate(UBaseType_t,UBaseType_t);
BaseType_t xQueueSend(QueueHandle_t,const void*,TickType_t);
BaseType_t xQueueReceive(QueueHandle_t,void*,TickType_t);
SemaphoreHandle_t xSemaphoreCreateMutex(void); SemaphoreHandle_t xSemaphoreCreateBinary(void);
BaseType_t xSemaphoreTake(SemaphoreHandle_t,TickType_t); BaseType_t xSemaphoreGive(SemaphoreHandle_t);
EventGroupHandle_t xEventGroupCreate(void);
EventBits_t xEventGroupSetBits(EventGroupHandle_t,EventBits_t);
EventBits_t xEventGroupClearBits(EventGroupHandle_t,EventBits_t);
EventBits_t xEventGroupWaitBits(EventGroupHandle_t,EventBits_t,BaseType_t,BaseType_t,TickType_t);
void vEventGroupDelete(EventGroupHandle_t);
EventBits_t xEventGroupGetBits(EventGroupHandle_t);
