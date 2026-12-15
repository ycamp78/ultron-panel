#pragma once
#include "FreeRTOS.h"
typedef void *StreamBufferHandle_t;
size_t xStreamBufferSend(StreamBufferHandle_t, const void *, size_t, TickType_t); size_t xStreamBufferReceive(StreamBufferHandle_t, void *, size_t, TickType_t);
BaseType_t xStreamBufferReset(StreamBufferHandle_t);
