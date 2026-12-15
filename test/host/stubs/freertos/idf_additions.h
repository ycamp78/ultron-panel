#pragma once
#include "FreeRTOS.h"
#include "task.h"
BaseType_t xTaskCreateWithCaps(TaskFunction_t f, const char *n, uint32_t stack, void *arg, UBaseType_t prio, TaskHandle_t *t, UBaseType_t caps);
void vTaskDeleteWithCaps(TaskHandle_t t);
